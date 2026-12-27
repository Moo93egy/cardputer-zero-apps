#ifndef CP0_HOME_PATH_H
#define CP0_HOME_PATH_H

#include <string>

// Paths in the source are written for the user "pi". Returns the same place for the user who runs the program.
std::string home_path(const std::string &pi_path);

// The Zero's own screen. With a monitor connected, /dev/fb0 can be the monitor.
std::string lcd_device();

#endif // CP0_HOME_PATH_H
