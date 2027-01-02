# Install local offline developer docs, llms.txt and compilable examples so
# LLM agents and developers on target machines need no GitHub access. Placed at
# the very end of install rules so all headers, libraries and .pc files exist.
find_program(_libliui_docs_python NAMES python3 python)
if(_libliui_docs_python)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/InstallSystemDocsRunner.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/InstallSystemDocsRunner.cmake"
        @ONLY)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallSystemDocsRunner.cmake")
endif()
