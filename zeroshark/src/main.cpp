#include "cli/remote.h"
#include "ui/app.h"

// With arguments: the headless capture for Wireshark on a PC (over SSH). Without: the app.
int main(int argc, char** argv) { return zeroshark::cli::wanted(argc, argv) ? zeroshark::cli::run(argc, argv) : zeroshark::ui::run(); }
