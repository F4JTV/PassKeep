#include "backend.h"

#if defined(Q_OS_ANDROID)
#include "backend_android.h"
#elif defined(Q_OS_WIN) && defined(PASSKEEP_WINDOWS_HELLO)
#include "backend_windows.h"
#elif defined(PASSKEEP_LINUX_FINGERPRINT)
#include "backend_linux.h"
#endif

namespace Biometrics {

std::unique_ptr<Backend> createPlatformBackend()
{
#if defined(Q_OS_ANDROID)
    return std::make_unique<AndroidBackend>();
#elif defined(Q_OS_WIN) && defined(PASSKEEP_WINDOWS_HELLO)
    return std::make_unique<WindowsBackend>();
#elif defined(PASSKEEP_LINUX_FINGERPRINT)
    return std::make_unique<LinuxBackend>();
#else
    return nullptr;
#endif
}

} // namespace Biometrics
