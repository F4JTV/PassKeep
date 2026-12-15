find_package(Qt6 REQUIRED COMPONENTS Test)

function(passkeep_add_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE passkeep_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    # The vault and clipboard tests need a QGuiApplication, without a display.
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

passkeep_add_test(tst_crypto)
# Argon2id("password", "somesaltsomesalt", t=2, m=8 MiB, p=1, 32 bytes) from the reference
# implementation: echo -n password | argon2 somesaltsomesalt -id -t 2 -k 8192 -p 1 -l 32 -r
target_compile_definitions(tst_crypto PRIVATE
    PASSKEEP_ARGON2_KAT="fd7e44552d83db6b9c2bc9dbd6d88fe0facd11df4654ac21fe8013fd7a05ebc3")
passkeep_add_test(tst_vaultfile)
passkeep_add_test(tst_csv)
passkeep_add_test(tst_passwordtools)
passkeep_add_test(tst_totp)
passkeep_add_test(tst_googlemigration)
passkeep_add_test(tst_syncprotocol)
passkeep_add_test(tst_sync)
passkeep_add_test(tst_qrreader)
target_compile_definitions(tst_qrreader PRIVATE PASSKEEP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
if(PASSKEEP_QR_CAMERA)
    passkeep_add_test(tst_qrcamera)
    target_compile_definitions(tst_qrcamera PRIVATE PASSKEEP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
endif()
passkeep_add_test(tst_vault)
passkeep_add_test(tst_quickunlock)
target_sources(tst_quickunlock PRIVATE fakebiometrics.h)

# Linux fingerprint back end: skipped by ctest, run by tests/linux/run_fprintd_mock_tests.sh
# against a stand-in for fprintd.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    passkeep_add_test(tst_linuxfingerprint)
endif()
