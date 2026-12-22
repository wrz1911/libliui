#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <poll.h>
#include <string>

#include <libeis.h>

namespace {

void fail(const char *message) {
    std::fprintf(stderr, "eis fixture: %s\n", message);
    std::exit(1);
}

void log_event(std::FILE *log, const char *name, double x = 0.0,
               double y = 0.0, std::uint32_t code = 0, bool pressed = false,
               const char *text = nullptr) {
    if (text != nullptr) {
        std::fprintf(log, "%s:%s\n", name, text);
    } else {
        std::fprintf(log, "%s:%.3f:%.3f:%u:%d\n", name, x, y, code,
                     pressed ? 1 : 0);
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <socket-path> <event-log>\n", argv[0]);
        return 2;
    }
    std::FILE *log = std::fopen(argv[2], "w");
    if (log == nullptr) {
        fail("cannot open event log");
    }
    std::setvbuf(log, nullptr, _IONBF, 0);

    eis *context = eis_new(nullptr);
    if (context == nullptr) {
        fail("cannot create EIS context");
    }
    if (eis_setup_backend_socket(context, argv[1]) < 0) {
        fail("cannot create EIS socket");
    }
    eis_seat *seat = nullptr;
    eis_device *device = nullptr;
    bool running = true;
    while (running) {
        pollfd descriptor{.fd = eis_get_fd(context), .events = POLLIN,
                          .revents = 0};
        const int polled = ::poll(&descriptor, 1, 1000);
        if (polled < 0) {
            fail("poll failed");
        }
        if (polled == 0) {
            continue;
        }
        eis_dispatch(context);
        while (eis_event *event = eis_get_event(context)) {
            switch (eis_event_get_type(event)) {
                case EIS_EVENT_CLIENT_CONNECT: {
                    eis_client *client = eis_event_get_client(event);
                    if (client == nullptr) {
                        break;
                    }
                    eis_client_connect(client);
                    seat = eis_client_new_seat(client, "libliui-test");
                    if (seat != nullptr) {
                        for (const auto capability :
                             {EIS_DEVICE_CAP_POINTER,
                              EIS_DEVICE_CAP_POINTER_ABSOLUTE,
                              EIS_DEVICE_CAP_BUTTON,
                              EIS_DEVICE_CAP_SCROLL,
                              EIS_DEVICE_CAP_KEYBOARD, EIS_DEVICE_CAP_TEXT,
                              EIS_DEVICE_CAP_TOUCH}) {
                            eis_seat_configure_capability(seat, capability);
                        }
                        eis_seat_add(seat);
                    }
                    break;
                }
                case EIS_EVENT_SEAT_BIND: {
                    if (device != nullptr) {
                        break;
                    }
                    eis_seat *bound_seat = eis_event_get_seat(event);
                    if (bound_seat == nullptr) {
                        break;
                    }
                    device = eis_seat_new_device(bound_seat);
                    if (device == nullptr) {
                        fail("cannot create EIS device");
                    }
                    eis_device_configure_type(device,
                                              EIS_DEVICE_TYPE_VIRTUAL);
                    eis_device_configure_name(device, "libliui-test-device");
                    for (const auto capability :
                         {EIS_DEVICE_CAP_POINTER,
                          EIS_DEVICE_CAP_POINTER_ABSOLUTE,
                          EIS_DEVICE_CAP_BUTTON, EIS_DEVICE_CAP_SCROLL,
                          EIS_DEVICE_CAP_KEYBOARD, EIS_DEVICE_CAP_TEXT,
                          EIS_DEVICE_CAP_TOUCH}) {
                        if (eis_event_seat_has_capability(event,
                                                          capability)) {
                            eis_device_configure_capability(device,
                                                            capability);
                        }
                    }
                    eis_region *region = eis_device_new_region(device);
                    if (region != nullptr) {
                        eis_region_set_size(region, 960, 600);
                        eis_region_set_mapping_id(region, "test-mapping");
                        eis_region_add(region);
                    }
                    eis_device_add(device);
                    eis_device_resume(device);
                    break;
                }
                case EIS_EVENT_POINTER_MOTION_ABSOLUTE:
                    log_event(log, "pointer_absolute",
                              eis_event_pointer_get_absolute_x(event),
                              eis_event_pointer_get_absolute_y(event));
                    break;
                case EIS_EVENT_BUTTON_BUTTON:
                    log_event(log, "button", 0.0, 0.0,
                              eis_event_button_get_button(event),
                              eis_event_button_get_is_press(event));
                    break;
                case EIS_EVENT_KEYBOARD_KEY:
                    log_event(log, "key", 0.0, 0.0,
                              eis_event_keyboard_get_key(event),
                              eis_event_keyboard_get_key_is_press(event));
                    break;
                case EIS_EVENT_TEXT_UTF8:
                    log_event(log, "text", 0.0, 0.0, 0, false,
                              eis_event_text_get_utf8(event));
                    break;
                case EIS_EVENT_TOUCH_DOWN:
                case EIS_EVENT_TOUCH_MOTION:
                    log_event(log, "touch", eis_event_touch_get_x(event),
                              eis_event_touch_get_y(event),
                              eis_event_touch_get_id(event), false);
                    break;
                case EIS_EVENT_TOUCH_UP: {
                    const std::string name =
                        eis_event_touch_get_is_cancel(event) ? "touch_cancel"
                                                             : "touch_up";
                    const std::uint32_t id = eis_event_touch_get_id(event);
                    std::fprintf(log, "%s:%u\n", name.c_str(), id);
                    break;
                }
                case EIS_EVENT_CLIENT_DISCONNECT:
                    running = false;
                    break;
                default:
                    break;
            }
            eis_event_unref(event);
        }
    }
    if (device != nullptr) {
        eis_device_unref(device);
    }
    if (seat != nullptr) {
        eis_seat_unref(seat);
    }
    eis_unref(context);
    std::fclose(log);
    return 0;
}
