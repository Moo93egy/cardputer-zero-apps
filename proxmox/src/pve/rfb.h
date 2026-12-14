#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <zlib.h>

namespace proxzero::rfb {

// DES-encrypts the 16-byte VNC challenge with the password (VNC authentication, RFC 6143 7.2.2).
std::string vnc_auth_response(const std::string& challenge, const std::string& password);

// Single-block DES (only what VNC authentication needs). Exposed for the tests.
void des_encrypt_block(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);

// The client side of the RFB protocol (VNC), transport-free: feed it what the server sends, send
// what out() collects. Pixels are kept as RGB565 (half the traffic of 32-bit colour).
// Encodings: Raw, CopyRect, Zlib, DesktopSize.
class Client {
 public:
  explicit Client(std::string password);
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  // Returns false on a protocol error (error() says why).
  bool feed(const char* data, size_t n);
  // Bytes to send to the server (cleared by the call).
  std::string take_out();

  bool ready() const { return state_ == State::Normal; }
  bool failed() const { return state_ == State::Failed; }
  const std::string& error() const { return error_; }
  const std::string& desktop_name() const { return name_; }
  int width() const { return w_; }
  int height() const { return h_; }
  const std::vector<uint16_t>& pixels() const { return fb_; }
  // Set when pixels changed since the last call.
  bool take_dirty();
  bool waiting_update() const { return waiting_; }

  // Asks for changes (incremental) or the whole screen.
  void request_update(bool incremental);
  void key(uint32_t keysym, bool down);
  void pointer(int x, int y, uint8_t buttons);

 private:
  enum class State { Version, SecTypes, SecType33, Challenge, SecResult, FailReason, ServerInit, Normal, Failed };
  bool fail(const std::string& why);
  bool step();  // handles one message when it is all there; false: wait for more
  bool rect();
  size_t avail() const { return in_.size() - pos_; }
  uint8_t u8(size_t at) const { return static_cast<uint8_t>(in_[pos_ + at]); }
  uint16_t u16(size_t at) const { return static_cast<uint16_t>((u8(at) << 8) | u8(at + 1)); }
  uint32_t u32(size_t at) const {
    return (uint32_t(u8(at)) << 24) | (uint32_t(u8(at + 1)) << 16) | (uint32_t(u8(at + 2)) << 8) | u8(at + 3);
  }
  void put_u8(uint8_t v) { out_ += static_cast<char>(v); }
  void put_u16(uint16_t v) { put_u8(v >> 8), put_u8(v & 0xff); }
  void put_u32(uint32_t v) { put_u16(v >> 16), put_u16(v & 0xffff); }
  void resize(int w, int h);
  void store_raw(const uint8_t* src, int x, int y, int w, int h);

  std::string password_;
  State state_ = State::Version;
  std::string in_;
  size_t pos_ = 0;
  std::string out_;
  std::string error_;
  std::string name_;
  int minor_ = 8;
  int w_ = 0, h_ = 0;
  std::vector<uint16_t> fb_;
  bool dirty_ = false;
  bool waiting_ = false;
  // FramebufferUpdate in progress
  int rects_left_ = 0;
  bool in_update_ = false;
  z_stream zs_{};
  bool zs_init_ = false;
  std::vector<uint8_t> zbuf_;
};

// X11 keysyms for the keys the app sends.
namespace keysym {
constexpr uint32_t kBackspace = 0xff08, kTab = 0xff09, kReturn = 0xff0d, kEscape = 0xff1b, kDelete = 0xffff;
constexpr uint32_t kHome = 0xff50, kLeft = 0xff51, kUp = 0xff52, kRight = 0xff53, kDown = 0xff54;
constexpr uint32_t kPageUp = 0xff55, kPageDown = 0xff56, kEnd = 0xff57, kInsert = 0xff63;
constexpr uint32_t kF1 = 0xffbe;
constexpr uint32_t kShiftL = 0xffe1, kControlL = 0xffe3, kAltL = 0xffe9, kSuperL = 0xffeb;
}  // namespace keysym

// True when the character needs Shift on a US keyboard (QEMU maps keysyms to scancodes with a US map).
bool needs_shift(char c);

}  // namespace proxzero::rfb
