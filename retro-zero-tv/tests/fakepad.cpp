// For vm-test.sh: a game controller that exists only in the kernel (uinput), laid out like an Xbox one. Its arguments are
// played one after the other: a button (south, east, west, start), left:MS / right:MS / up:MS / down:MS on the stick,
// leave:MS holds Select and Start together, wait:MS waits.
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static int g_fd;
static void send(int type, int code, int value) {
  for (const input_event& e : {input_event{{}, static_cast<__u16>(type), static_cast<__u16>(code), value}, input_event{{}, EV_SYN, SYN_REPORT, 0}})
    if (write(g_fd, &e, sizeof e) != sizeof e) std::perror("write");
}

int main(int argc, char** argv) {
  g_fd = open("/dev/uinput", O_WRONLY);
  ioctl(g_fd, UI_SET_EVBIT, EV_KEY);
  ioctl(g_fd, UI_SET_EVBIT, EV_ABS);
  for (int b : {BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR, BTN_SELECT, BTN_START}) ioctl(g_fd, UI_SET_KEYBIT, b);
  const struct {
    __u16 code;
    int min, max;
  } axes[] = {{ABS_X, -32768, 32767}, {ABS_Y, -32768, 32767}, {ABS_Z, 0, 1023}, {ABS_RZ, 0, 1023}};
  for (const auto& a : axes) {
    uinput_abs_setup s{};
    s.code = a.code, s.absinfo.minimum = a.min, s.absinfo.maximum = a.max;
    ioctl(g_fd, UI_ABS_SETUP, &s);
  }
  uinput_setup s{};
  s.id = {BUS_USB, 0x045e, 0x028e, 1};
  std::strcpy(s.name, "Test controller");
  ioctl(g_fd, UI_DEV_SETUP, &s);
  if (ioctl(g_fd, UI_DEV_CREATE) != 0) return std::perror("uinput"), 1;
  for (int i = 1; i < argc; ++i) {
    const std::string word = argv[i], what = word.substr(0, word.find(':'));
    const int ms = word.size() > what.size() ? std::atoi(word.c_str() + what.size() + 1) : 120;
    int type = EV_KEY, code = -1, value = 1;
    if (what == "south") code = BTN_SOUTH;
    if (what == "east") code = BTN_EAST;
    if (what == "west") code = BTN_WEST;
    if (what == "start") code = BTN_START;
    if (what == "left" || what == "right") type = EV_ABS, code = ABS_X, value = what == "left" ? -30000 : 30000;
    if (what == "up" || what == "down") type = EV_ABS, code = ABS_Y, value = what == "up" ? -30000 : 30000;
    if (what == "leave") send(EV_KEY, BTN_SELECT, 1), code = BTN_START;
    if (code >= 0) send(type, code, value);
    usleep(static_cast<useconds_t>(ms) * 1000);
    if (code >= 0) send(type, code, 0), usleep(300000);
    if (what == "leave") send(EV_KEY, BTN_SELECT, 0);
  }
  return 0;
}
