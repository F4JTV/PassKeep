cmake_minimum_required(VERSION 3.21)

project(Passkeep
    VERSION 1.2.0
    DESCRIPTION "Password manager protected by a master password"
    LANGUAGES C CXX)

# C++/WinRT (Windows Hello) needs C++20 with MSVC; C++17 elsewhere. Sources are UTF-8 (French
# texts): MSVC must not read them in the code page of Windows.
if(MSVC)
    set(CMAKE_CXX_STANDARD 20)
    add_compile_options(/utf-8)
else()
    set(CMAKE_CXX_STANDARD 17)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt 6.4 (Ubuntu 24.04) or later; Android needs Qt 6.11 or later (see packaging/android).
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Svg Concurrent)
qt_standard_project_setup()
if(QT_KNOWN_POLICY_QTP0001)
    qt_policy(SET QTP0001 NEW)
endif()

option(PASSKEEP_BUILD_TESTS "Build the unit tests" OFF)

# --- Monocypher (Argon2id, XChaCha20-Poly1305, BLAKE2b), bundled -------------------------------
add_library(monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(monocypher PUBLIC third_party/monocypher)
set_target_properties(monocypher PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 99)

# --- Core: everything but the interface, shared with the tests ---------------------------------
add_library(passkeep_core STATIC
    src/appsettings.cpp src/appsettings.h
    src/autolock.cpp src/autolock.h
    src/biometrics/backend.cpp src/biometrics/backend.h
    src/crypto.cpp src/crypto.h
    src/csvio.cpp src/csvio.h
    src/entry.cpp src/entry.h
    src/entrymodel.cpp src/entrymodel.h
    src/fileio.cpp src/fileio.h
    src/generatorservice.cpp src/generatorservice.h
    src/passwordtools.cpp src/passwordtools.h
    src/platform.cpp src/platform.h
    src/quickunlock.cpp src/quickunlock.h
    src/secureclipboard.cpp src/secureclipboard.h
    src/vault.cpp src/vault.h
    src/vaultfile.cpp src/vaultfile.h)
target_include_directories(passkeep_core PUBLIC src)
target_link_libraries(passkeep_core PUBLIC Qt6::Core Qt6::Gui Qt6::Concurrent monocypher)
set_target_properties(passkeep_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(passkeep_core PUBLIC QT_NO_CAST_FROM_ASCII)

# Biometric unlock: Android Keystore + BiometricPrompt, Windows Hello, Linux fprintd (D-Bus) with
# a session key in the kernel keyring.
if(ANDROID)
    target_sources(passkeep_core PRIVATE src/biometrics/backend_android.cpp src/biometrics/backend_android.h)
elseif(WIN32 AND MSVC)
    target_sources(passkeep_core PRIVATE src/biometrics/backend_windows.cpp src/biometrics/backend_windows.h)
    target_compile_definitions(passkeep_core PRIVATE PASSKEEP_WINDOWS_HELLO NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(passkeep_core PRIVATE /permissive-)
    target_link_libraries(passkeep_core PRIVATE WindowsApp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_sources(passkeep_core PRIVATE src/biometrics/backend_linux.cpp src/biometrics/backend_linux.h)
    target_compile_definitions(passkeep_core PRIVATE PASSKEEP_LINUX_FINGERPRINT)
    target_link_libraries(passkeep_core PUBLIC Qt6::DBus)
endif()

# --- Application ---------------------------------------------------------------------------------
qt_add_executable(passkeep WIN32 MACOSX_BUNDLE src/main.cpp)
target_compile_definitions(passkeep PRIVATE PASSKEEP_VERSION="${PROJECT_VERSION}")
target_link_libraries(passkeep PRIVATE passkeep_core Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
set_target_properties(passkeep PROPERTIES OUTPUT_NAME passkeep)

set(PASSKEEP_QML_FILES
    qml/Main.qml
    qml/Theme.qml
    qml/AppToolBar.qml
    qml/Avatar.qml
    qml/BrandPage.qml
    qml/ConfirmDialog.qml
    qml/EntryDelegate.qml
    qml/EntryEditPage.qml
    qml/EntryViewPage.qml
    qml/FieldRow.qml
    qml/FingerprintPrompt.qml
    qml/GeneratorPage.qml
    qml/GeneratorPanel.qml
    qml/ChangePasswordPage.qml
    qml/ImportDialog.qml
    qml/PasswordDialog.qml
    qml/PasswordField.qml
    qml/ScrollPage.qml
    qml/SectionCard.qml
    qml/SettingsPage.qml
    qml/SetupPage.qml
    qml/StrengthBar.qml
    qml/Toast.qml
    qml/UnlockPage.qml
    qml/VaultPage.qml)
foreach(qml_file IN LISTS PASSKEEP_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

file(GLOB PASSKEEP_ICON_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" resources/icons/*.svg)
list(APPEND PASSKEEP_ICON_FILES resources/icons/passkeep.png resources/icons/passkeep.svg)
list(REMOVE_DUPLICATES PASSKEEP_ICON_FILES)
foreach(icon_file IN LISTS PASSKEEP_ICON_FILES)
    get_filename_component(icon_name "${icon_file}" NAME)
    set_source_files_properties("${icon_file}" PROPERTIES QT_RESOURCE_ALIAS "icons/${icon_name}")
endforeach()

qt_add_qml_module(passkeep
    URI Passkeep
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES ${PASSKEEP_QML_FILES}
    RESOURCES ${PASSKEEP_ICON_FILES})

# --- Platforms -----------------------------------------------------------------------------------
if(WIN32)
    set(PASSKEEP_ICO "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/passkeep.ico")
    file(TO_CMAKE_PATH "${PASSKEEP_ICO}" PASSKEEP_ICO)
    configure_file(packaging/windows/passkeep.rc.in "${CMAKE_CURRENT_BINARY_DIR}/passkeep.rc" @ONLY)
    target_sources(passkeep PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/passkeep.rc")
endif()

if(ANDROID)
    if(NOT PASSKEEP_ANDROID_VERSION_CODE)
        math(EXPR PASSKEEP_ANDROID_VERSION_CODE
             "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    endif()
    # Launcher icons and application name (packaging/android/res), and the Java helper of the
    # biometric unlock (packaging/android/src).
    set(PASSKEEP_ANDROID_PACKAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/android-package")
    if(NOT QT_IS_ANDROID_MULTI_ABI_EXTERNAL_PROJECT)
        file(REMOVE_RECURSE "${PASSKEEP_ANDROID_PACKAGE_DIR}")
        file(COPY packaging/android/res packaging/android/src DESTINATION "${PASSKEEP_ANDROID_PACKAGE_DIR}")
    endif()
    qt_add_android_permission(passkeep NAME android.permission.USE_BIOMETRIC)
    set_target_properties(passkeep PROPERTIES
        # Application ID: it can never change once the application is installed on phones.
        QT_ANDROID_PACKAGE_NAME "fr.passkeep.app"
        QT_ANDROID_APP_NAME "@string/app_name"
        QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE "${PASSKEEP_ANDROID_VERSION_CODE}"
        QT_ANDROID_MIN_SDK_VERSION 28      # Android 9
        QT_ANDROID_TARGET_SDK_VERSION 36   # Android 16
        QT_ANDROID_PACKAGE_SOURCE_DIR "${PASSKEEP_ANDROID_PACKAGE_DIR}")
endif()

if(NOT ANDROID)
    include(GNUInstallDirs)
    install(TARGETS passkeep
        BUNDLE DESTINATION .
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# --- Tests ---------------------------------------------------------------------------------------
if(PASSKEEP_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    add_subdirectory(tests)
endif()
