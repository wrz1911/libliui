if(LIBLIUI_BUILD_MEDIA)
    add_executable(libliui_media_core_test test_core.cpp)
    target_link_libraries(libliui_media_core_test PRIVATE libliui_media_core)
    libliui_add_test(NAME media.core COMMAND libliui_media_core_test)
    set_tests_properties(media.core PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_core_static_test test_core.cpp)
        target_link_libraries(libliui_media_core_static_test PRIVATE
            libliui_media_core_static)
        libliui_add_test(NAME media.static_core
            COMMAND libliui_media_core_static_test)
        set_tests_properties(media.static_core PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT)
    add_executable(libliui_media_audio_output_test audio_output.cpp)
    target_link_libraries(libliui_media_audio_output_test PRIVATE
        libliui_media_audio_output)
    libliui_add_test(NAME media.audio_output
        COMMAND libliui_media_audio_output_test)
    # libpipewire keeps process-global allocations that LSan reports at exit;
    # keep leak checking for libliui sources in the other tests.
    set_tests_properties(media.audio_output PROPERTIES TIMEOUT 30
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_audio_output_static_test
            audio_output.cpp)
        target_link_libraries(libliui_media_audio_output_static_test PRIVATE
            libliui_media_audio_output_static)
        libliui_add_test(NAME media.static_audio_output
            COMMAND libliui_media_audio_output_static_test)
        set_tests_properties(media.static_audio_output PROPERTIES TIMEOUT 30
            ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    endif()

    libliui_add_test(NAME media.audio_output.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_audio_output>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_audio_output_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.audio_output.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.audio_output.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.audio_output.abi_headers PROPERTIES
            TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_LOCAL)
    add_executable(libliui_media_local_test local.cpp)
    target_link_libraries(libliui_media_local_test PRIVATE
        libliui_media_local)
    libliui_add_test(NAME media.local COMMAND libliui_media_local_test)
    set_tests_properties(media.local PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_local_static_test local.cpp)
        target_link_libraries(libliui_media_local_static_test PRIVATE
            libliui_media_local_static)
        libliui_add_test(NAME media.static_local
            COMMAND libliui_media_local_static_test)
        set_tests_properties(media.static_local PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.local.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_local>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_local_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.local.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.local.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.local.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PROVIDERS)
    add_executable(libliui_media_providers_test providers.cpp)
    target_link_libraries(libliui_media_providers_test PRIVATE
        libliui_media_providers)
    libliui_add_test(NAME media.providers COMMAND libliui_media_providers_test)
    set_tests_properties(media.providers PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_providers_static_test providers.cpp)
        target_link_libraries(libliui_media_providers_static_test PRIVATE
            libliui_media_providers_static)
        libliui_add_test(NAME media.static_providers
            COMMAND libliui_media_providers_static_test)
        set_tests_properties(media.static_providers PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.providers.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_providers>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_providers_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.providers.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.providers.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.providers.abi_headers PROPERTIES
            TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_NET)
    add_executable(libliui_media_net_test net.cpp)
    target_link_libraries(libliui_media_net_test PRIVATE
        libliui_media_net)
    libliui_add_test(NAME media.net COMMAND libliui_media_net_test)
    set_tests_properties(media.net PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_net_static_test net.cpp)
        target_link_libraries(libliui_media_net_static_test PRIVATE
            libliui_media_net_static)
        libliui_add_test(NAME media.static_net
            COMMAND libliui_media_net_static_test)
        set_tests_properties(media.static_net PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.net.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_net>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_net_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.net.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.net.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.net.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    add_executable(libliui_media_accounts_test accounts.cpp)
    target_link_libraries(libliui_media_accounts_test PRIVATE
        libliui_media_accounts)
    libliui_add_test(NAME media.accounts COMMAND libliui_media_accounts_test)
    set_tests_properties(media.accounts PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_accounts_static_test accounts.cpp)
        target_link_libraries(libliui_media_accounts_static_test PRIVATE
            libliui_media_accounts_static)
        libliui_add_test(NAME media.static_accounts
            COMMAND libliui_media_accounts_static_test)
        set_tests_properties(media.static_accounts PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.accounts.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_accounts>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_accounts_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.accounts.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.accounts.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.accounts.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING)
    add_executable(libliui_media_accounts_keyring_test accounts_keyring.cpp)
    target_link_libraries(libliui_media_accounts_keyring_test PRIVATE
        libliui_media_accounts_keyring)
    libliui_add_test(NAME media.accounts_keyring
        COMMAND libliui_media_accounts_keyring_test)
    set_tests_properties(media.accounts_keyring PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_accounts_keyring_static_test
            accounts_keyring.cpp)
        target_link_libraries(libliui_media_accounts_keyring_static_test
            PRIVATE libliui_media_accounts_keyring_static)
        libliui_add_test(NAME media.static_accounts_keyring
            COMMAND libliui_media_accounts_keyring_static_test)
        set_tests_properties(media.static_accounts_keyring PROPERTIES
            TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.accounts_keyring.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_accounts_keyring>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_accounts_keyring_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.accounts_keyring.abi_symbols PROPERTIES
        TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.accounts_keyring.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.accounts_keyring.abi_headers PROPERTIES
            TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_OAUTH)
    add_executable(libliui_media_oauth_test oauth.cpp)
    target_link_libraries(libliui_media_oauth_test PRIVATE
        libliui_media_oauth)
    libliui_add_test(NAME media.oauth COMMAND libliui_media_oauth_test)
    set_tests_properties(media.oauth PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_oauth_static_test oauth.cpp)
        target_link_libraries(libliui_media_oauth_static_test PRIVATE
            libliui_media_oauth_static)
        libliui_add_test(NAME media.static_oauth
            COMMAND libliui_media_oauth_static_test)
        set_tests_properties(media.static_oauth PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.oauth.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_oauth>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_oauth_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.oauth.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.oauth.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.oauth.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS)
    add_executable(libliui_media_oauth_accounts_test oauth_accounts.cpp)
    target_link_libraries(libliui_media_oauth_accounts_test PRIVATE
        libliui_media_oauth_accounts)
    libliui_add_test(NAME media.oauth_accounts
        COMMAND libliui_media_oauth_accounts_test)
    set_tests_properties(media.oauth_accounts PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_oauth_accounts_static_test
            oauth_accounts.cpp)
        target_link_libraries(libliui_media_oauth_accounts_static_test
            PRIVATE libliui_media_oauth_accounts_static)
        libliui_add_test(NAME media.static_oauth_accounts
            COMMAND libliui_media_oauth_accounts_static_test)
        set_tests_properties(media.static_oauth_accounts PROPERTIES
            TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.oauth_accounts.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_oauth_accounts>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_oauth_accounts_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.oauth_accounts.abi_symbols PROPERTIES
        TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.oauth_accounts.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.oauth_accounts.abi_headers PROPERTIES
            TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_LYRICS)
    add_executable(libliui_media_lyrics_test lyrics.cpp)
    target_link_libraries(libliui_media_lyrics_test PRIVATE
        libliui_media_lyrics)
    libliui_add_test(NAME media.lyrics COMMAND libliui_media_lyrics_test)
    set_tests_properties(media.lyrics PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_lyrics_static_test lyrics.cpp)
        target_link_libraries(libliui_media_lyrics_static_test PRIVATE
            libliui_media_lyrics_static)
        libliui_add_test(NAME media.static_lyrics
            COMMAND libliui_media_lyrics_static_test)
        set_tests_properties(media.static_lyrics PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.lyrics.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_lyrics>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_lyrics_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.lyrics.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.lyrics.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.lyrics.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PLAYLIST)
    add_executable(libliui_media_playlist_test playlist.cpp)
    target_link_libraries(libliui_media_playlist_test PRIVATE
        libliui_media_playlist)
    libliui_add_test(NAME media.playlist COMMAND libliui_media_playlist_test)
    set_tests_properties(media.playlist PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_playlist_static_test playlist.cpp)
        target_link_libraries(libliui_media_playlist_static_test PRIVATE
            libliui_media_playlist_static)
        libliui_add_test(NAME media.static_playlist
            COMMAND libliui_media_playlist_static_test)
        set_tests_properties(media.static_playlist PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.playlist.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_playlist>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_playlist_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.playlist.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.playlist.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.playlist.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PLAYLIST AND LIBLIUI_BUILD_MEDIA_LYRICS AND
   LIBLIUI_BUILD_MEDIA_OAUTH)
    add_executable(libliui_media_bad_input_test bad_input.cpp)
    target_link_libraries(libliui_media_bad_input_test PRIVATE
        libliui_media_playlist libliui_media_lyrics libliui_media_oauth)
    libliui_add_test(NAME media.bad_input COMMAND libliui_media_bad_input_test)
    set_tests_properties(media.bad_input PROPERTIES TIMEOUT 30)
endif()

if(LIBLIUI_BUILD_MEDIA AND LIBLIUI_BUILD_MEDIA_PLAYER AND
   LIBLIUI_BUILD_MEDIA_LIBRARY)
    add_executable(libliui_media_stress_test stress.cpp)
    target_link_libraries(libliui_media_stress_test PRIVATE
        libliui_core libliui_media_player libliui_media_library)
    libliui_add_test(NAME media.stress COMMAND libliui_media_stress_test)
    set_tests_properties(media.stress PROPERTIES TIMEOUT 60)

    if(LIBLIUI_BUILD_MEDIA_PLAYLIST AND LIBLIUI_BUILD_MEDIA_LYRICS AND
       LIBLIUI_BUILD_MEDIA_OAUTH)
        add_executable(libliui_media_bench bench.cpp)
        target_link_libraries(libliui_media_bench PRIVATE
            libliui_ui libliui_media_playlist libliui_media_lyrics
            libliui_media_oauth libliui_media_player
            libliui_media_library)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_COVER)
    add_executable(libliui_media_cover_test cover.cpp)
    target_link_libraries(libliui_media_cover_test PRIVATE
        libliui_media_cover PkgConfig::TAGLIB_COVER)
    libliui_add_test(NAME media.cover COMMAND libliui_media_cover_test)
    set_tests_properties(media.cover PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_cover_static_test cover.cpp)
        target_link_libraries(libliui_media_cover_static_test PRIVATE
            libliui_media_cover_static PkgConfig::TAGLIB_COVER)
        libliui_add_test(NAME media.static_cover
            COMMAND libliui_media_cover_static_test)
        set_tests_properties(media.static_cover PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.cover.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_cover>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_cover_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.cover.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.cover.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.cover.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_LIBRARY)
    add_executable(libliui_media_library_test library.cpp)
    target_link_libraries(libliui_media_library_test PRIVATE
        libliui_media_library)
    libliui_add_test(NAME media.library COMMAND libliui_media_library_test)
    set_tests_properties(media.library PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_library_static_test library.cpp)
        target_link_libraries(libliui_media_library_static_test PRIVATE
            libliui_media_library_static)
        libliui_add_test(NAME media.static_library
            COMMAND libliui_media_library_static_test)
        set_tests_properties(media.static_library PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.library.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_library>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_library_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.library.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.library.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.library.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_METADATA)
    add_executable(libliui_media_metadata_test metadata.cpp)
    target_link_libraries(libliui_media_metadata_test PRIVATE
        libliui_media_metadata PkgConfig::TAGLIB_METADATA)
    libliui_add_test(NAME media.metadata COMMAND libliui_media_metadata_test)
    set_tests_properties(media.metadata PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_metadata_static_test metadata.cpp)
        target_link_libraries(libliui_media_metadata_static_test PRIVATE
            libliui_media_metadata_static PkgConfig::TAGLIB_METADATA)
        libliui_add_test(NAME media.static_metadata
            COMMAND libliui_media_metadata_static_test)
        set_tests_properties(media.static_metadata PROPERTIES TIMEOUT 30)
    endif()

    libliui_add_test(NAME media.metadata.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_metadata>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_metadata_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.metadata.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.metadata.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.metadata.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PLAYER)
    add_executable(libliui_media_player_test player.cpp)
    target_link_libraries(libliui_media_player_test PRIVATE
        libliui_media_player)
    libliui_add_test(NAME media.player COMMAND libliui_media_player_test)
    set_tests_properties(media.player PROPERTIES TIMEOUT 20)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_player_static_test player.cpp)
        target_link_libraries(libliui_media_player_static_test PRIVATE
            libliui_media_player_static)
        libliui_add_test(NAME media.static_player
            COMMAND libliui_media_player_static_test)
        set_tests_properties(media.static_player PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.player.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_player>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_player_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.player.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.player.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.player.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE)
    add_executable(libliui_media_audio_decode_test audio_decode.cpp)
    target_link_libraries(libliui_media_audio_decode_test PRIVATE
        libliui_media_audio_decode)
    libliui_add_test(NAME media.audio_decode
        COMMAND libliui_media_audio_decode_test)
    set_tests_properties(media.audio_decode PROPERTIES TIMEOUT 20)

    add_executable(libliui_media_audio_stream_bench
        audio_stream_bench.cpp)
    target_link_libraries(libliui_media_audio_stream_bench PRIVATE
        libliui_media_audio_decode)
    libliui_add_test(NAME media.audio_stream_bench
        COMMAND libliui_media_audio_stream_bench)
    set_tests_properties(media.audio_stream_bench PROPERTIES TIMEOUT 30)

    if(LIBLIUI_BUILD_STATIC)
        add_executable(libliui_media_audio_decode_static_test
            audio_decode.cpp)
        target_link_libraries(libliui_media_audio_decode_static_test PRIVATE
            libliui_media_audio_decode_static)
        libliui_add_test(NAME media.static_audio_decode
            COMMAND libliui_media_audio_decode_static_test)
        set_tests_properties(media.static_audio_decode PROPERTIES TIMEOUT 20)
    endif()

    libliui_add_test(NAME media.audio_decode.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_audio_decode>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_audio_decode_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.audio_decode.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.audio_decode.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.audio_decode.abi_headers PROPERTIES
            TIMEOUT 20)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA)
    libliui_add_test(NAME media.abi_symbols
        COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM}
            -DLIBRARY=$<TARGET_FILE:libliui_media_core>
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi.txt
            -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
    set_tests_properties(media.abi_symbols PROPERTIES TIMEOUT 10)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        libliui_add_test(NAME media.abi_headers
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
                --root ${PROJECT_SOURCE_DIR}
                --clang ${CMAKE_C_COMPILER}
                --surface media
                --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_media_core_abi_headers.txt)
        set_tests_properties(media.abi_headers PROPERTIES TIMEOUT 20)
    endif()
endif()
