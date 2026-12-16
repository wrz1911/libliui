#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_CORE_BUILD)
#        define LIBLIUI_MEDIA_CORE_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_CORE_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_CORE_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_AUDIO_DECODE_BUILD)
#        define LIBLIUI_MEDIA_AUDIO_DECODE_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_AUDIO_DECODE_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_AUDIO_DECODE_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_PLAYER_BUILD)
#        define LIBLIUI_MEDIA_PLAYER_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_PLAYER_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_PLAYER_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_LOCAL_BUILD)
#        define LIBLIUI_MEDIA_LOCAL_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_LOCAL_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_LOCAL_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_AUDIO_OUTPUT_BUILD)
#        define LIBLIUI_MEDIA_AUDIO_OUTPUT_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_AUDIO_OUTPUT_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_AUDIO_OUTPUT_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_UI_BUILD)
#        define LIBLIUI_MEDIA_UI_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_UI_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_UI_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_PROVIDERS_BUILD)
#        define LIBLIUI_MEDIA_PROVIDERS_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_PROVIDERS_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_PROVIDERS_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_NET_BUILD)
#        define LIBLIUI_MEDIA_NET_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_NET_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_NET_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_ACCOUNTS_BUILD)
#        define LIBLIUI_MEDIA_ACCOUNTS_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_ACCOUNTS_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_ACCOUNTS_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_ACCOUNTS_KEYRING_BUILD)
#        define LIBLIUI_MEDIA_ACCOUNTS_KEYRING_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_ACCOUNTS_KEYRING_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_ACCOUNTS_KEYRING_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_OAUTH_BUILD)
#        define LIBLIUI_MEDIA_OAUTH_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_OAUTH_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_OAUTH_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_OAUTH_ACCOUNTS_BUILD)
#        define LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_LYRICS_BUILD)
#        define LIBLIUI_MEDIA_LYRICS_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_LYRICS_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_LYRICS_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_PLAYLIST_BUILD)
#        define LIBLIUI_MEDIA_PLAYLIST_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_PLAYLIST_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_PLAYLIST_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_COVER_BUILD)
#        define LIBLIUI_MEDIA_COVER_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_COVER_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_COVER_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_LIBRARY_BUILD)
#        define LIBLIUI_MEDIA_LIBRARY_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_LIBRARY_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_LIBRARY_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_MEDIA_METADATA_BUILD)
#        define LIBLIUI_MEDIA_METADATA_API __declspec(dllexport)
#    else
#        define LIBLIUI_MEDIA_METADATA_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_MEDIA_METADATA_API __attribute__((visibility("default")))
#endif
