#!/usr/bin/env python3
"""Optional end-to-end AT-SPI projection test.

The CTest environment does not necessarily have a session/accessibility bus,
so the script derives the usual /run/user/<uid> addresses and skips cleanly
when Atspi, GI, or the bus is unavailable.
"""

from __future__ import annotations

import os
import subprocess
import sys
import time
from pathlib import Path


def skip(reason: str) -> int:
    print(f"SKIP: {reason}")
    return 0


def find_application(desktop, name: str):
    for index in range(desktop.get_child_count()):
        child = desktop.get_child_at_index(index)
        if child is not None and (child.get_name() or "") == name:
            return child
    return None


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_atspi.py FIXTURE", file=sys.stderr)
        return 2
    fixture = Path(sys.argv[1])
    if not fixture.exists():
        print(f"missing fixture: {fixture}", file=sys.stderr)
        return 2

    uid = os.getuid()
    runtime = Path(os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{uid}"))
    session_bus = os.environ.get("DBUS_SESSION_BUS_ADDRESS")
    if not session_bus:
        bus_socket = runtime / "bus"
        if not bus_socket.exists():
            return skip("no session bus")
        session_bus = f"unix:path={bus_socket}"
    if not (runtime / "at-spi" / "bus_0").exists():
        return skip("no accessibility bus")

    env = os.environ.copy()
    env["XDG_RUNTIME_DIR"] = str(runtime)
    env["DBUS_SESSION_BUS_ADDRESS"] = session_bus
    # Atspi itself connects during import/init, so this client process needs the
    # same session address as the child fixture.
    os.environ["XDG_RUNTIME_DIR"] = str(runtime)
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = session_bus

    try:
        import gi

        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi, GLib
    except Exception as error:
        return skip(f"Atspi/GI unavailable: {error}")

    name = f"libliui-atspi-fixture-{os.getpid()}"
    process = subprocess.Popen(
        [str(fixture), name],
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
    )
    try:
        try:
            Atspi.init()
            desktop = Atspi.get_desktop(0)
        except Exception as error:
            return skip(f"AT-SPI desktop unavailable: {error}")

        app = None
        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline:
            if process.poll() is not None:
                if process.returncode == 3:
                    return skip("accessibility bus unavailable in fixture")
                stderr = process.stderr.read() if process.stderr is not None else ""
                print(f"fixture exited early ({process.returncode}): {stderr}",
                      file=sys.stderr)
                return 1
            app = find_application(desktop, name)
            if app is not None:
                break
            time.sleep(0.05)
        if app is None:
            print("AT-SPI application was not registered", file=sys.stderr)
            return 1

        window = app.get_child_at_index(0)
        def find_child(name: str):
            if window is None:
                return None
            for index in range(window.get_child_count()):
                child = window.get_child_at_index(index)
                if child is not None and (child.get_name() or "") == name:
                    return child
            return None
        button = find_child("OK Button")
        slider = find_child("Amount Slider")
        editor = find_child("Editor")
        generic = find_child("Generic Node")
        terminal = find_child("Terminal")
        if (window is None or button is None or slider is None or
                editor is None or generic is None or terminal is None or
                window.get_name() != "Fixture Window" or
                button.get_role_name() != "button" or
                slider.get_role_name() != "slider" or
                editor.get_role_name() not in ("text", "text field", "entry") or
                terminal.get_role_name() != "terminal" or
                generic.get_role_name() != "unknown"):
            print("unexpected AT-SPI tree", file=sys.stderr)
            return 1
        terminal_text = terminal.get_text_iface()
        wide_rect = terminal_text.get_character_extents(
            2, Atspi.CoordType.WINDOW)
        combining_rect = terminal_text.get_character_extents(
            5, Atspi.CoordType.WINDOW)
        if (terminal_text.get_character_count() != 6 or
                wide_rect is None or abs(wide_rect.x - 26.0) > 1.0 or
                abs(wide_rect.y - 160.0) > 1.0 or
                abs(wide_rect.width - 16.0) > 1.0 or
                abs(wide_rect.height - 16.0) > 1.0 or
                combining_rect is None or
                abs(combining_rect.x - 10.0) > 1.0 or
                abs(combining_rect.y - 176.0) > 1.0 or
                abs(combining_rect.width - 8.0) > 1.0 or
                abs(combining_rect.height - 16.0) > 1.0 or
                terminal_text.get_caret_offset() != 2 or
                terminal_text.get_n_selections() != 1 or
                Atspi.Text.get_text(terminal, 0, 6) != "A 界\ne\u0301" or
                terminal.get_n_actions() != 3 or
                terminal.get_action_name(0) != "focus" or
                terminal.get_action_name(1) != "announce" or
                terminal.get_action_name(2) != "scroll"):
            print("unexpected AT-SPI terminal projection", file=sys.stderr)
            return 1
        # Read-only terminal surfaces still accept AT-SPI text scrolling; the
        # request must reach the World action named "scroll".
        if not terminal_text.scroll_substring_to(
                0, 1, Atspi.ScrollType.BOTTOM_EDGE):
            print("AT-SPI terminal scroll was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 5.0
        terminal_scrolled = False
        while time.monotonic() < deadline:
            if "scrolled terminal" == (terminal.get_description() or ""):
                terminal_scrolled = True
                break
            time.sleep(0.05)
        if not terminal_scrolled:
            print("AT-SPI terminal scroll did not reach the World",
                  file=sys.stderr)
            return 1
        announcements = []

        def on_announcement(event):
            try:
                source = event.source
                source_name = source.get_name() if source is not None else ""
            except Exception:
                source_name = ""
            data = event.any_data
            for attribute in ("get_variant", "get_string"):
                if not hasattr(data, attribute):
                    continue
                try:
                    nested = getattr(data, attribute)()
                    if hasattr(nested, "get_string"):
                        data = nested.get_string()
                    elif isinstance(nested, str):
                        data = nested
                    else:
                        data = nested
                    break
                except Exception:
                    continue
            if isinstance(data, bytes):
                data = data.decode("utf-8", "replace")
            if source_name == "Terminal":
                announcements.append((event.detail1, str(data)))

        listener = Atspi.EventListener.new(on_announcement)
        if not listener.register("object:announcement"):
            print("AT-SPI announcement listener could not register",
                  file=sys.stderr)
            return 1
        announce_index = None
        for index in range(terminal.get_n_actions()):
            if terminal.get_action_name(index) == "announce":
                announce_index = index
                break
        if announce_index is None or not terminal.do_action(announce_index):
            print("terminal announce action was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 3.0
        main_context = GLib.MainContext.default()
        while time.monotonic() < deadline:
            if len(announcements) >= 2:
                break
            while main_context.pending():
                main_context.iteration(False)
            time.sleep(0.02)
        extra_deadline = time.monotonic() + 0.25
        while time.monotonic() < extra_deadline:
            while main_context.pending():
                main_context.iteration(False)
            time.sleep(0.02)
        listener.deregister("object:announcement")
        if (len(announcements) != 2 or
                sorted(message for _, message in announcements) !=
                ["chunk-49", "immediate"] or
                [politeness for politeness, message in announcements
                 if message == "immediate"] != [2] or
                [politeness for politeness, message in announcements
                 if message == "chunk-49"] != [1]):
            print(f"unexpected AT-SPI announcements: {announcements}",
                  file=sys.stderr)
            return 1
        if (editor.get_n_actions() != 3 or
                editor.get_action_name(0) != "set_text_selection" or
                editor.get_action_name(1) != "scroll" or
                editor.get_action_name(2) != "focus"):
            print("AT-SPI did not expose all World actions",
                  file=sys.stderr)
            return 1
        if (slider.get_description() != "Adjust the amount" or
                slider.get_help_text() != "Use arrow keys" or
                not slider.is_value() or
                abs(slider.get_current_value() - 25.0) > 0.001 or
                abs(slider.get_minimum_value() - 0.0) > 0.001 or
                abs(slider.get_maximum_value() - 100.0) > 0.001 or
                not slider.get_state_set().contains(Atspi.StateType.ACTIVE)):
            print("unexpected AT-SPI value/description mapping",
                  file=sys.stderr)
            return 1

        if not button.do_action(0):
            print("AT-SPI DoAction was rejected", file=sys.stderr)
            return 1

        if not slider.set_current_value(50.0):
            print("AT-SPI Value write was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 5.0
        updated_value = False
        while time.monotonic() < deadline:
            try:
                if abs(slider.get_current_value() - 50.0) < 0.001:
                    updated_value = True
                    break
            except Exception:
                break
            time.sleep(0.05)
        if not updated_value:
            print("AT-SPI Value did not update the World", file=sys.stderr)
            return 1

        text_iface = editor.get_text_iface()
        char_rect = text_iface.get_character_extents(
            1, Atspi.CoordType.WINDOW)
        if (char_rect is None or abs(char_rect.x - 30.0) > 1.0 or
                abs(char_rect.y - 115.0) > 1.0 or
                abs(char_rect.width - 8.0) > 1.0 or
                abs(char_rect.height - 14.0) > 1.0):
            print("AT-SPI Text did not use supplied character rects",
                  file=sys.stderr)
            return 1
        if not text_iface.add_selection(0, 3):
            print("AT-SPI text selection was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 5.0
        selected = False
        while time.monotonic() < deadline:
            try:
                if text_iface.get_n_selections() == 1:
                    selected = True
                    break
            except Exception:
                break
            time.sleep(0.05)
        if not selected:
            print("AT-SPI text selection did not update the World", file=sys.stderr)
            return 1

        if not text_iface.scroll_substring_to(
                0, 3, Atspi.ScrollType.ANYWHERE):
            print("AT-SPI text scroll was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 5.0
        scrolled = False
        while time.monotonic() < deadline:
            try:
                if (editor.get_description() or "") == "scrolled":
                    scrolled = True
                    break
            except Exception:
                break
            time.sleep(0.05)
        if not scrolled:
            print("AT-SPI text scroll did not update the World", file=sys.stderr)
            return 1

        if not editor.do_action(2):
            print("AT-SPI secondary action was rejected", file=sys.stderr)
            return 1
        deadline = time.monotonic() + 5.0
        focused = False
        while time.monotonic() < deadline:
            try:
                if (editor.get_description() or "") == "focused":
                    focused = True
                    break
            except Exception:
                break
            time.sleep(0.05)
        if not focused:
            print("AT-SPI secondary action did not update the World",
                  file=sys.stderr)
            return 1

        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline:
            if process.poll() is not None:
                break
            try:
                if button.get_name() == "Clicked":
                    return 0
            except Exception:
                break
            time.sleep(0.05)
        print("World action did not update the AT-SPI projection", file=sys.stderr)
        return 1
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=1.0)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=1.0)


if __name__ == "__main__":
    raise SystemExit(main())
