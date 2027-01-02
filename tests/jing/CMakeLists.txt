find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME jing.ui_smoke
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_smoke.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.ui_smoke PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.agency
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_agency.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.agency PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.agency_r11
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_agency_r11.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.agency_r11 PROPERTIES TIMEOUT 60)
    if(TARGET libliui_image)
        set_tests_properties(jing.agency
            PROPERTIES ENVIRONMENT "LIBLIUI_EXPECT_PNG=1")
    endif()
    if(TARGET libliui_unixd)
    libliui_add_test(NAME jing.agency_remote
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_agency.py
                $<TARGET_FILE:libliui_jing>
                $<TARGET_FILE:libliui_unixd>)
        set_tests_properties(jing.agency_remote PROPERTIES TIMEOUT 60)
        if(TARGET libliui_image)
            set_tests_properties(jing.agency_remote
                PROPERTIES ENVIRONMENT "LIBLIUI_EXPECT_PNG=1")
        endif()
    endif()
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(DBUS_RUN_SESSION)
        libliui_add_test(NAME jing.desktop_control
            COMMAND ${DBUS_RUN_SESSION} --
                ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_desktop.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.desktop_control PROPERTIES TIMEOUT 40)
    endif()
    libliui_add_test(NAME jing.atspi
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_atspi.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.atspi PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.stream
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_stream.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.stream PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.scroll
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_scroll.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.scroll PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.process_fold
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_process_fold.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.process_fold PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.render
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_render.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.render PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.session_delete
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_session_delete.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.session_delete PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.parallel
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_parallel.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.parallel PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.background_modal
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_background_modal.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.background_modal PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.fallback
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_fallback.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.fallback PROPERTIES TIMEOUT 40)
    libliui_add_test(NAME jing.jobs_view
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_jobs.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.jobs_view PROPERTIES TIMEOUT 40)
    libliui_add_test(NAME jing.timer
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_timer.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.timer PROPERTIES TIMEOUT 40)
    libliui_add_test(NAME jing.timer_persist
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_timer_persist.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.timer_persist PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.notify
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_notify.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.notify PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.instance
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_instance.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.instance PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.icon
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_icon.py
            $<TARGET_FILE:libliui_jing_icon>)
    set_tests_properties(jing.icon PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.goal
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_goal.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.goal PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.ask
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_ask.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.ask PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.web_search
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_web_search.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.web_search PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.rpc
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_rpc.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.rpc PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME jing.rpc_clients
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_rpc_clients.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.rpc_clients PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME jing.rpc_pending_replay
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_rpc_pending.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.rpc_pending_replay PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME jing.slow_client
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_slow_client.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.slow_client PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.rpc_headless
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_rpc_headless.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.rpc_headless PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.shared_state
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_shared_state.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.shared_state PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.session_affinity
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_session_affinity.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.session_affinity PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME jing.rpc_stress
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_rpc_stress.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.rpc_stress PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.storage_perf
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_storage_perf.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.storage_perf PROPERTIES TIMEOUT 150)
    libliui_add_test(NAME jing.local_daemon_client
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_local_daemon_client.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.local_daemon_client PROPERTIES TIMEOUT 150)
    if(TARGET libliui_unixd)
        libliui_add_test(NAME jing.remote_attribution
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_attribution.py
                $<TARGET_FILE:libliui_jing>
                $<TARGET_FILE:libliui_unixd>)
        set_tests_properties(jing.remote_attribution PROPERTIES TIMEOUT 40)
        libliui_add_test(NAME jing.remote_fs_edit
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_fs_edit.py
                $<TARGET_FILE:libliui_jing>
                $<TARGET_FILE:libliui_unixd>)
        set_tests_properties(jing.remote_fs_edit PROPERTIES TIMEOUT 40)
        libliui_add_test(NAME jing.image_input
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_image_input.py
                $<TARGET_FILE:libliui_jing>
                ${PROJECT_SOURCE_DIR}/tests/desktop/ocr-hello.png)
        set_tests_properties(jing.image_input PROPERTIES TIMEOUT 40)
        libliui_add_test(NAME jing.remote_resume
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_resume.py
            $<TARGET_FILE:libliui_jing>
            $<TARGET_FILE:libliui_unixd>)
    set_tests_properties(jing.remote_resume PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.remote_hosts
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_hosts.py
                $<TARGET_FILE:libliui_jing>
                $<TARGET_FILE:libliui_unixd>)
        set_tests_properties(jing.remote_hosts PROPERTIES TIMEOUT 90)
        libliui_add_test(NAME jing.host_windows
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_host_windows.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.host_windows PROPERTIES TIMEOUT 90)
        libliui_add_test(NAME jing.host_add
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_host_add.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.host_add PROPERTIES TIMEOUT 90)
        libliui_add_test(NAME jing.remote_session
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_session.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.remote_session PROPERTIES TIMEOUT 90)
        libliui_add_test(NAME jing.remote_clients
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_remote_clients.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.remote_clients PROPERTIES TIMEOUT 120)
    endif()
    if(TARGET libliui_jing_backup_helper)
        libliui_add_test(NAME jing.backup_helper
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_backup_helper.py
                $<TARGET_FILE:libliui_jing_backup_helper>)
        set_tests_properties(jing.backup_helper PROPERTIES TIMEOUT 40)
    endif()
    libliui_add_test(NAME jing.recovery_ui
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_recovery.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.recovery_ui PROPERTIES TIMEOUT 40)
    # Formerly orphan Python tests: 8 run headless over --mode rpc with isolated
    # temporary JING_STATE_DIR; contract needs Wayland (SKIP: without WAYLAND_DISPLAY).
    libliui_add_test(NAME jing.testkit_f3
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_testkit_f3.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.testkit_f3 PROPERTIES TIMEOUT 150
        RESOURCE_LOCK libliui_gui_display)
    foreach(_case IN ITEMS
            auth_401
            contract
            document_parsing
            files_api
            model_catalog
            multimodal
            observability
            web_chat
            web_tools)
        libliui_add_test(NAME jing.${_case}
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_${_case}.py
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(jing.${_case} PROPERTIES TIMEOUT 60)
    endforeach()
    set_tests_properties(jing.contract PROPERTIES
        RESOURCE_LOCK libliui_gui_display)

    # Tests touching WAYLAND_DISPLAY share one resource lock so parallel ctest
    # never spawns overlapping windows or steals focus on a live desktop.
    set(_libliui_jing_display_tests
        jing.ui_smoke
        jing.agency
        jing.agency_r11
        jing.human_input_seq
        jing.agency_remote
        jing.desktop_control
        jing.atspi
        jing.stream
        jing.scroll
        jing.process_fold
        jing.render
        jing.session_delete
        jing.parallel
        jing.background_modal
        jing.fallback
        jing.jobs_view
        jing.timer
        jing.timer_persist
        jing.notify
        jing.instance
        jing.icon
        jing.goal
        jing.ask
        jing.web_search
        jing.local_daemon_client
        jing.host_windows
        jing.host_add
        jing.remote_session
        jing.remote_clients
        jing.recovery_ui
        jing.contract
    )
    foreach(_t IN LISTS _libliui_jing_display_tests)
        if(TEST ${_t})
            set_tests_properties(${_t} PROPERTIES
                RESOURCE_LOCK libliui_gui_display)
        endif()
    endforeach()
    libliui_add_test(NAME jing.human_input_seq
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_human_input_seq.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.human_input_seq PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME jing.m1_explicit_sid
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m1_explicit_sid.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m1_explicit_sid PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME jing.m2_approval_protocol
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m2_approval_protocol.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m2_approval_protocol PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME jing.m3_inbox_rpc
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m3_inbox_rpc.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m3_inbox_rpc PROPERTIES TIMEOUT 180)
    libliui_add_test(NAME jing.m4_parallel_runtime
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m4_parallel_runtime.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m4_parallel_runtime PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.m4_gui_parallel
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m4_gui_parallel.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m4_gui_parallel PROPERTIES TIMEOUT 90 RESOURCE_LOCK libliui_gui_display)
    libliui_add_test(NAME jing.p3g_actor_ask
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_p3g_actor_ask.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.p3g_actor_ask PROPERTIES TIMEOUT 120 RESOURCE_LOCK libliui_gui_display)
    libliui_add_test(NAME jing.p3t_time_pack
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_p3t_time_pack.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.p3t_time_pack PROPERTIES TIMEOUT 120 RESOURCE_LOCK libliui_gui_display)
    libliui_add_test(NAME jing.r1_explicit_scope
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_r1_explicit_scope.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.r1_explicit_scope PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME jing.r2_timeouts_repro
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_r2_timeouts_repro.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.r2_timeouts_repro PROPERTIES TIMEOUT 120 RESOURCE_LOCK libliui_gui_display)
    libliui_add_test(NAME jing.m5_worktree
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_jing_m5_worktree.py
            $<TARGET_FILE:libliui_jing>)
    set_tests_properties(jing.m5_worktree PROPERTIES TIMEOUT 120 RESOURCE_LOCK libliui_gui_display)
endif()
