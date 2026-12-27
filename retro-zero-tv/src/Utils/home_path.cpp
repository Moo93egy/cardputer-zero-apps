#include "home_path.h"

#include <pwd.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>

std::string home_path(const std::string &pi_path)
{
    static const std::string home = [] {
        const char *env = std::getenv("HOME");
        if (env && env[0] == '/') return std::string(env);
        const passwd *user = getpwuid(getuid());
        return std::string(user && user->pw_dir && user->pw_dir[0] == '/' ? user->pw_dir : "/home/pi");
    }();
    const std::string pi = "/home/pi";
    return pi_path.compare(0, pi.size(), pi) == 0 ? home + pi_path.substr(pi.size()) : pi_path;
}

std::string lcd_device()
{
    const char *env = std::getenv("LV_LINUX_FBDEV_DEVICE");
    if (env && env[0]) return env;
    if (access("/dev/fb_lcd", F_OK) == 0) return "/dev/fb_lcd";
    std::ifstream list("/proc/fb");
    std::string number, name;
    while (list >> number && std::getline(list, name)) {
        if (name.find("st7789v") != std::string::npos) return "/dev/fb" + number;
    }
    return "/dev/fb0";
}
