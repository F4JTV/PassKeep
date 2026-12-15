// Biometric unlock of Passkeep on Android.
//
// A 256-bit AES key is created in the Android Keystore with "user authentication required" and
// "invalidated by biometric enrollment": it never leaves the secure hardware, and each use needs
// a strong biometric (class 3: fingerprint, or face on phones where face unlock is class 3).
// The key encrypts the vault data key (AES-GCM); the result is stored by the C++ side.
//
// Every request ends with exactly one call of onResult(request, status, data, message), on the
// main thread of Android.
package fr.passkeep.app;

import android.content.Context;
import android.content.DialogInterface;
import android.content.pm.PackageManager;
import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.BiometricPrompt;
import android.os.Build;
import android.os.CancellationSignal;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyPermanentlyInvalidatedException;
import android.security.keystore.KeyProperties;

import java.security.Key;
import java.security.KeyStore;
import java.util.Arrays;
import java.util.concurrent.Executor;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

public final class BiometricHelper {
    // Results, as in src/biometrics/backend.h.
    public static final int RESULT_OK = 0;
    public static final int RESULT_CANCELLED = 1;
    public static final int RESULT_FAILED = 2;
    public static final int RESULT_INVALIDATED = 3;
    public static final int RESULT_UNAVAILABLE = 4;

    // Availability, as in src/biometrics/backend.h.
    public static final int AVAILABLE = 0;
    public static final int NO_HARDWARE = 1;
    public static final int NONE_ENROLLED = 2;
    public static final int NOT_READY = 3;

    private static final String KEYSTORE = "AndroidKeyStore";
    private static final String TRANSFORMATION = "AES/GCM/NoPadding";
    private static final int IV_SIZE = 12;
    private static final int TAG_BITS = 128;

    private static native void onResult(long request, int status, byte[] data, String message);

    private BiometricHelper() {}

    @SuppressWarnings("deprecation") // canAuthenticate() is the only check on Android 10
    public static int availability(Context context) {
        try {
            if (Build.VERSION.SDK_INT >= 30) {
                BiometricManager manager = context.getSystemService(BiometricManager.class);
                if (manager == null)
                    return NO_HARDWARE;
                return fromManager(manager.canAuthenticate(BiometricManager.Authenticators.BIOMETRIC_STRONG));
            }
            if (Build.VERSION.SDK_INT == 29) {
                BiometricManager manager = context.getSystemService(BiometricManager.class);
                if (manager == null)
                    return NO_HARDWARE;
                return fromManager(manager.canAuthenticate());
            }
            // Android 9: fingerprints only; whether one is enrolled is known when the prompt opens.
            if (!context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_FINGERPRINT))
                return NO_HARDWARE;
            return AVAILABLE;
        } catch (Exception e) {
            return NOT_READY;
        }
    }

    private static int fromManager(int code) {
        switch (code) {
        case BiometricManager.BIOMETRIC_SUCCESS:
            return AVAILABLE;
        case BiometricManager.BIOMETRIC_ERROR_NO_HARDWARE:
            return NO_HARDWARE;
        case BiometricManager.BIOMETRIC_ERROR_NONE_ENROLLED:
            return NONE_ENROLLED;
        default:
            return NOT_READY;
        }
    }

    // Creates (or replaces) the key named alias, then encrypts secret after a biometric check.
    // Result data: IV (12 bytes) followed by the ciphertext and its tag.
    public static void encrypt(final Context context, final long request, final String alias, final byte[] secret,
                               final String title, final String subtitle, final String negative) {
        final Cipher cipher;
        try {
            deleteKey(alias);
            SecretKey key = createKey(alias);
            cipher = Cipher.getInstance(TRANSFORMATION);
            cipher.init(Cipher.ENCRYPT_MODE, key);
        } catch (Exception e) {
            Arrays.fill(secret, (byte) 0);
            post(context, request, RESULT_FAILED, null, e.toString());
            return;
        }
        authenticate(context, request, cipher, title, subtitle, negative, new Finisher() {
            @Override
            public byte[] finish(Cipher authenticated) throws Exception {
                try {
                    byte[] encrypted = authenticated.doFinal(secret);
                    byte[] iv = authenticated.getIV();
                    byte[] out = new byte[iv.length + encrypted.length];
                    System.arraycopy(iv, 0, out, 0, iv.length);
                    System.arraycopy(encrypted, 0, out, iv.length, encrypted.length);
                    return out;
                } finally {
                    Arrays.fill(secret, (byte) 0);
                }
            }

            @Override
            public void abandon() {
                Arrays.fill(secret, (byte) 0);
            }
        });
    }

    // Decrypts blob (IV + ciphertext, made by encrypt) after a biometric check.
    public static void decrypt(final Context context, final long request, final String alias, final byte[] blob,
                               final String title, final String subtitle, final String negative) {
        final Cipher cipher;
        try {
            KeyStore store = KeyStore.getInstance(KEYSTORE);
            store.load(null);
            Key key = store.getKey(alias, null);
            if (key == null) {
                // Data restored from another phone, or key removed: nothing can decrypt the blob.
                post(context, request, RESULT_INVALIDATED, null, "missing key");
                return;
            }
            if (blob.length <= IV_SIZE) {
                post(context, request, RESULT_INVALIDATED, null, "invalid data");
                return;
            }
            cipher = Cipher.getInstance(TRANSFORMATION);
            cipher.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(TAG_BITS, blob, 0, IV_SIZE));
        } catch (KeyPermanentlyInvalidatedException e) {
            // A fingerprint was added or all were removed since the key was created.
            deleteKey(alias);
            post(context, request, RESULT_INVALIDATED, null, e.toString());
            return;
        } catch (Exception e) {
            post(context, request, RESULT_FAILED, null, e.toString());
            return;
        }
        authenticate(context, request, cipher, title, subtitle, negative, new Finisher() {
            @Override
            public byte[] finish(Cipher authenticated) throws Exception {
                return authenticated.doFinal(blob, IV_SIZE, blob.length - IV_SIZE);
            }

            @Override
            public void abandon() {}
        });
    }

    public static void deleteKey(String alias) {
        try {
            KeyStore store = KeyStore.getInstance(KEYSTORE);
            store.load(null);
            if (store.containsAlias(alias))
                store.deleteEntry(alias);
        } catch (Exception e) {
            // Nothing to remove.
        }
    }

    private static SecretKey createKey(String alias) throws Exception {
        KeyGenParameterSpec.Builder spec = new KeyGenParameterSpec.Builder(alias,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .setUserAuthenticationRequired(true)
                .setInvalidatedByBiometricEnrollment(true);
        if (Build.VERSION.SDK_INT >= 30) {
            // Every use needs a strong biometric; the phone's PIN or pattern is not accepted.
            spec.setUserAuthenticationParameters(0, KeyProperties.AUTH_BIOMETRIC_STRONG);
        }
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE);
        generator.init(spec.build());
        return generator.generateKey();
    }

    private interface Finisher {
        byte[] finish(Cipher authenticated) throws Exception;
        void abandon();
    }

    private static void authenticate(final Context context, final long request, final Cipher cipher,
                                     final String title, final String subtitle, final String negative,
                                     final Finisher finisher) {
        final Executor executor = context.getMainExecutor();
        executor.execute(new Runnable() {
            @Override
            public void run() {
                final boolean[] done = {false};
                final CancellationSignal cancel = new CancellationSignal();
                try {
                    BiometricPrompt.Builder builder = new BiometricPrompt.Builder(context)
                            .setTitle(title)
                            .setNegativeButton(negative, executor, new DialogInterface.OnClickListener() {
                                @Override
                                public void onClick(DialogInterface dialog, int which) {
                                    if (done[0])
                                        return;
                                    done[0] = true;
                                    finisher.abandon();
                                    onResult(request, RESULT_CANCELLED, null, null);
                                }
                            });
                    if (subtitle != null && !subtitle.isEmpty())
                        builder.setSubtitle(subtitle);
                    if (Build.VERSION.SDK_INT >= 29)
                        builder.setConfirmationRequired(false);
                    if (Build.VERSION.SDK_INT >= 30)
                        builder.setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_STRONG);
                    BiometricPrompt prompt = builder.build();
                    prompt.authenticate(new BiometricPrompt.CryptoObject(cipher), cancel, executor,
                            new BiometricPrompt.AuthenticationCallback() {
                                @Override
                                public void onAuthenticationSucceeded(BiometricPrompt.AuthenticationResult result) {
                                    if (done[0])
                                        return;
                                    done[0] = true;
                                    byte[] data;
                                    try {
                                        BiometricPrompt.CryptoObject crypto = result.getCryptoObject();
                                        Cipher authenticated = crypto != null && crypto.getCipher() != null
                                                ? crypto.getCipher() : cipher;
                                        data = finisher.finish(authenticated);
                                    } catch (Exception e) {
                                        onResult(request, RESULT_FAILED, null, e.toString());
                                        return;
                                    }
                                    onResult(request, RESULT_OK, data, null);
                                    Arrays.fill(data, (byte) 0);
                                }

                                @Override
                                public void onAuthenticationError(int code, CharSequence message) {
                                    if (done[0])
                                        return;
                                    done[0] = true;
                                    finisher.abandon();
                                    // The negative button goes through its own listener.
                                    boolean cancelled = code == BiometricPrompt.BIOMETRIC_ERROR_USER_CANCELED
                                            || code == BiometricPrompt.BIOMETRIC_ERROR_CANCELED;
                                    int status = cancelled ? RESULT_CANCELLED
                                            : (code == BiometricPrompt.BIOMETRIC_ERROR_NO_BIOMETRICS
                                               || code == BiometricPrompt.BIOMETRIC_ERROR_HW_NOT_PRESENT
                                               || code == BiometricPrompt.BIOMETRIC_ERROR_HW_UNAVAILABLE)
                                              ? RESULT_UNAVAILABLE : RESULT_FAILED;
                                    onResult(request, status, null, message != null ? message.toString() : null);
                                }

                                @Override
                                public void onAuthenticationFailed() {
                                    // Not recognised: the prompt stays open and says so.
                                }
                            });
                } catch (Exception e) {
                    if (!done[0]) {
                        done[0] = true;
                        finisher.abandon();
                        onResult(request, RESULT_FAILED, null, e.toString());
                    }
                }
            }
        });
    }

    private static void post(Context context, final long request, final int status, final byte[] data,
                             final String message) {
        context.getMainExecutor().execute(new Runnable() {
            @Override
            public void run() {
                onResult(request, status, data, message);
            }
        });
    }
}
