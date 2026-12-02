// dnt-cli: the desktop product. Connects to JMRI's DCC++ over TCP server or
// a DCC-EX command station, and drives the throttle core from the keyboard
// (live keys) or from a script on standard input.
//
//   dnt-cli [--host <host> --port <port>] [--settings <file>] [--display]
//
// Interactive when standard input is a terminal; otherwise every line of
// standard input is a typed command, which makes sessions scriptable.

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "commands.hpp"
#include "display.hpp"
#include "dccex/framer.hpp"
#include "dnt/throttle.hpp"
#include "keys.hpp"
#include "live.hpp"
#include "status.hpp"

namespace {

constexpr std::uint32_t kReconnectMs = 2000;
constexpr std::uint32_t kProtocolProbeMs = 150;

volatile sig_atomic_t g_stop = 0;
void on_signal(int) { g_stop = 1; }

std::uint32_t now_ms() {
  using namespace std::chrono;
  return static_cast<std::uint32_t>(
      duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void write_all(int fd, const char* data, std::size_t len) {
  while (len > 0) {
    const ssize_t n = ::write(fd, data, len);
    if (n < 0) {
      if (errno == EINTR) continue;
      return;
    }
    data += n;
    len -= static_cast<std::size_t>(n);
  }
}

void out(const std::string& s) { write_all(STDOUT_FILENO, s.data(), s.size()); }

std::string trim_newline(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  return s;
}

// --- Terminal ------------------------------------------------------------------------

class Terminal {
public:
  bool interactive() const { return interactive_; }

  void enter_raw() {
    interactive_ = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (!interactive_) return;
    tcgetattr(STDIN_FILENO, &saved_);
    termios raw = saved_;
    raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~static_cast<tcflag_t>(IXON | ICRNL);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    raw_ = true;
  }

  void enable_protocol() {
    out(cli::sequences::kEnableProtocol);
    protocol_ = true;
  }

  // Display mode: the alternate screen, cursor hidden. restore() leaves it.
  void enter_display() {
    out("\x1b[?1049h\x1b[?25l\x1b[H\x1b[2J");
    display_ = true;
  }

  // The terminal's size, or 0 x 0 if it cannot be read.
  void size(int& columns, int& rows) const {
    winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
      columns = ws.ws_col;
      rows = ws.ws_row;
    } else {
      columns = rows = 0;
    }
  }

  void restore() {
    if (display_) out("\x1b[?25h\x1b[?1049l");
    display_ = false;
    if (protocol_) out(cli::sequences::kDisableProtocol);
    protocol_ = false;
    if (raw_) {
      out("\r\x1b[2K");
      tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
    }
    raw_ = false;
  }

private:
  bool interactive_ = false;
  bool raw_ = false;
  bool protocol_ = false;
  bool display_ = false;
  termios saved_{};
};

Terminal g_terminal;
void restore_terminal() { g_terminal.restore(); }

// --- Connection ------------------------------------------------------------------------

class Connection {
public:
  enum class State { Idle, Connecting, Connected, Waiting };

  void set_target(const std::string& host, std::uint16_t port) {
    host_ = host;
    port_ = port;
    has_target_ = true;
  }
  void clear_target() { has_target_ = false; }
  bool has_target() const { return has_target_; }

  State state() const { return state_; }
  int fd() const { return fd_; }
  std::string target() const { return host_ + ":" + std::to_string(port_); }

  // Starts a non-blocking connect. Returns false with `error` set on failure.
  bool start(std::string& error) {
    close_socket();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string port = std::to_string(port_);
    const int rc = getaddrinfo(host_.c_str(), port.c_str(), &hints, &res);
    if (rc != 0 || res == nullptr) {
      error = std::string("cannot resolve ") + host_ + ": " + gai_strerror(rc);
      return false;
    }
    fd_ = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd_ < 0) {
      freeaddrinfo(res);
      error = std::string("socket: ") + std::strerror(errno);
      return false;
    }
    fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL) | O_NONBLOCK);
    int one = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    const int c = ::connect(fd_, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (c == 0) {
      state_ = State::Connected;
      return true;
    }
    if (errno != EINPROGRESS) {
      error = std::string("connect: ") + std::strerror(errno);
      close_socket();
      return false;
    }
    state_ = State::Connecting;
    return true;
  }

  // After the socket becomes writable while connecting.
  bool finish_connect(std::string& error) {
    int err = 0;
    socklen_t len = sizeof err;
    getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);
    if (err != 0) {
      error = std::string("connect: ") + std::strerror(err);
      close_socket();
      return false;
    }
    state_ = State::Connected;
    return true;
  }

  void send(const char* data, std::size_t len) {
    if (state_ != State::Connected) return;
    while (len > 0) {
      const ssize_t n = ::send(fd_, data, len, 0);
      if (n < 0) {
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          pollfd p{fd_, POLLOUT, 0};
          ::poll(&p, 1, 100);
          continue;
        }
        return;  // the read side notices the failure
      }
      data += n;
      len -= static_cast<std::size_t>(n);
    }
  }

  void wait_to_retry(std::uint32_t now) {
    close_socket();
    state_ = State::Waiting;
    retry_at_ = now + kReconnectMs;
  }
  bool retry_due(std::uint32_t now) const {
    return state_ == State::Waiting && static_cast<std::int32_t>(now - retry_at_) >= 0;
  }

  void stop() {
    close_socket();
    state_ = State::Idle;
  }

private:
  void close_socket() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

  std::string host_;
  std::uint16_t port_ = 0;
  bool has_target_ = false;
  State state_ = State::Idle;
  int fd_ = -1;
  std::uint32_t retry_at_ = 0;
};

// --- Application --------------------------------------------------------------------------

class App {
public:
  App() : throttle_(&App::send_thunk, this), held_(false, "") {}

  int run(int argc, char** argv);

private:
  static void send_thunk(void* self, const char* data, std::size_t len) {
    static_cast<App*>(self)->send(data, len);
  }

  void send(const char* data, std::size_t len) {
    if (log_) print_line(">> " + trim_newline(std::string(data, len)));
    connection_.send(data, len);
  }

  void print_line(const std::string& line) {
    if (display_) {
      messages_.push_back(line);
      if (messages_.size() > 50) messages_.pop_front();
      redraw(/*force=*/true);
      return;
    }
    if (g_terminal.interactive()) {
      out("\r\x1b[2K" + line + "\r\n");
      redraw(/*force=*/true);
    } else {
      out(line + "\n");
    }
  }

  // Display mode: builds the whole frame and writes it if it changed.
  void redraw_display() {
    int columns = 0;
    int rows = 0;
    g_terminal.size(columns, rows);
    std::string frame = "\x1b[H";
    if (columns < cli::kDisplayColumns || rows < cli::kDisplayRows) {
      frame += cli::too_small_message(columns, rows) + "\x1b[J";
    } else {
      controls_.selected = live_.selected();
      const auto lines = cli::display_frame(throttle_.view(), controls_, editor_.text(), prompt_open_, messages_);
      for (std::size_t i = 0; i < lines.size(); ++i) {
        frame += lines[i] + "\x1b[K";
        if (i + 1 < lines.size()) frame += "\r\n";
      }
      frame += "\x1b[J";
    }
    if (frame == last_frame_) return;
    last_frame_ = frame;
    out(frame);
  }

  void redraw(bool force) {
    if (display_) {
      if (force) last_frame_.clear();
      redraw_display();
      return;
    }
    const auto& view = throttle_.view();
    if (!force && view.revision == shown_revision_ && prompt_open_ == shown_prompt_ &&
        live_.selected() == shown_cab_ && editor_.text() == shown_text_) {
      return;
    }
    shown_revision_ = view.revision;
    shown_prompt_ = prompt_open_;
    shown_cab_ = live_.selected();
    shown_text_ = editor_.text();

    if (shown_station_ != view.station) {
      shown_station_ = view.station;
      if (!shown_station_.empty()) print_line("station: " + shown_station_);  // redraws
    }

    const bool live = g_terminal.interactive();
    const std::string status = cli::format_status(view, live_.selected(), live);
    if (!live) {
      if (status != last_printed_status_) out(status + "\n");
      last_printed_status_ = status;
      return;
    }
    out("\r\x1b[2K" + (prompt_open_ ? ":" + editor_.text() : status));
  }

  // Reads the settings file, if there is one. A file with a bad line is
  // left alone: defaults are used and nothing is saved this session.
  void load_settings_file() {
    if (settings_path_.empty()) return;
    std::ifstream in(settings_path_);
    if (!in) return;  // none yet: the defaults
    std::ostringstream text;
    text << in.rdbuf();
    dnt::Settings s;
    std::string error;
    if (!cli::load_settings(text.str(), s, error) || !throttle_.set_settings(s)) {
      print_line("! " + settings_path_ + ": " + (error.empty() ? "refused" : error) +
                 "; using defaults, and not saving settings this session");
      settings_path_.clear();
    }
  }

  // Writes the settings file whole: to a temporary file, then renamed over
  // the old one, so it is never left half written.
  void save_settings() {
    if (settings_path_.empty()) return;
    for (std::string::size_type slash = settings_path_.find('/', 1); slash != std::string::npos;
         slash = settings_path_.find('/', slash + 1)) {
      ::mkdir(settings_path_.substr(0, slash).c_str(), 0755);  // existing folders are fine
    }
    const std::string temp = settings_path_ + ".tmp";
    {
      std::ofstream out_file(temp, std::ios::trunc);
      out_file << cli::settings_file_text(throttle_.settings());
      if (!out_file.flush()) {
        print_line("! could not write " + temp);
        return;
      }
    }
    if (std::rename(temp.c_str(), settings_path_.c_str()) != 0) {
      print_line("! could not save " + settings_path_ + ": " + std::strerror(errno));
    }
  }

  void connect_now(std::uint32_t now) {
    std::string error;
    if (!connection_.start(error)) {
      print_line("! " + error + "; retrying");
      connection_.wait_to_retry(now);
      return;
    }
    if (connection_.state() == Connection::State::Connected) on_connected();
  }

  void on_connected() {
    print_line("connected to " + connection_.target());
    framer_log_.reset();
    throttle_.set_connected(true);
  }

  void on_disconnected(std::uint32_t now, const std::string& why) {
    print_line("! disconnected: " + why);
    throttle_.set_connected(false);
    if (connection_.has_target()) {
      connection_.wait_to_retry(now);
    } else {
      connection_.stop();
    }
  }

  void execute(const cli::Command& c, std::uint32_t now) {
    using Kind = cli::Command::Kind;
    switch (c.kind) {
      case Kind::Empty: break;
      case Kind::Inputs:
        for (const auto& in : c.inputs) throttle_.handle(in);
        break;
      case Kind::Connect:
        connection_.set_target(c.host, c.port);
        throttle_.set_connected(false);
        connect_now(now);
        break;
      case Kind::Disconnect:
        connection_.clear_target();
        connection_.stop();
        throttle_.set_connected(false);
        print_line("disconnected");
        break;
      case Kind::View:
        print_line(cli::format_status(throttle_.view(), live_.selected(), g_terminal.interactive()) +
                   " (revision " + std::to_string(throttle_.view().revision) + ")");
        break;
      case Kind::Raw: {
        std::string text = c.text;
        if (text.back() != '\n') text += '\n';
        send(text.data(), text.size());
        break;
      }
      case Kind::Log:
        log_ = c.on;
        break;
      case Kind::Wait:
        if (g_terminal.interactive()) print_line("! wait is for scripts");
        else wait_until_ = now + c.ms;
        break;
      case Kind::Quit:
        quit_ = true;
        break;
      case Kind::Help:
        for (const std::string& line : split_lines(cli::command_help())) print_line(line);
        if (g_terminal.interactive()) {
          print_line("live keys: Up/Down speed, Tab cab, f/n/r direction, h horn (hold), b bell,");
          print_line("  j/k F-A/F-B, x cab stop, ! layout stop, 0-9 * # A-D keypad, : command");
        }
        break;
      case Kind::Route:
      case Kind::Button: {
        dnt::Settings s = throttle_.settings();
        cli::apply_setting(c, s);
        if (!throttle_.set_settings(s)) print_line("! settings refused");
        print_line(cli::format_settings(throttle_.settings()));
        save_settings();
        break;
      }
      case Kind::Settings:
        print_line(cli::format_settings(throttle_.settings()));
        print_line(settings_path_.empty() ? "settings are not saved" : "saved in " + settings_path_);
        break;
      case Kind::Screen: {
        dnt::ui::Framebuffer fb;
        dnt::ui::render(throttle_.view(), fb);
        for (const std::string& line : cli::oled_rows(fb)) print_line(line);
        break;
      }
      case Kind::Recent:
        for (const std::string& line : split_lines(cli::format_recent(throttle_.view()) + "\n")) print_line(line);
        break;
      case Kind::Error:
        print_line("! " + c.text);
        break;
    }
  }

  static std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> lines;
    std::string::size_type start = 0, pos;
    while ((pos = s.find('\n', start)) != std::string::npos) {
      lines.push_back(s.substr(start, pos - start));
      start = pos + 1;
    }
    if (start < s.size()) lines.push_back(s.substr(start));
    return lines;
  }

  void on_key_events(std::vector<cli::KeyEvent>& raw, std::uint32_t now) {
    std::vector<cli::KeyEvent> events;
    for (const auto& e : raw) held_.on_event(e, now, events);
    raw.clear();
    handle_key_events(events, now);
  }

  void handle_key_events(const std::vector<cli::KeyEvent>& events, std::uint32_t now) {
    for (const auto& e : events) {
      if (prompt_open_) {
        const auto outcome = editor_.on_key(e);
        if (outcome == cli::LineEditor::Outcome::Submitted) {
          const std::string line = editor_.text();
          prompt_open_ = false;
          editor_.clear();
          redraw(true);
          execute(cli::parse_command(line), now);
        } else if (outcome == cli::LineEditor::Outcome::Cancelled) {
          prompt_open_ = false;
          editor_.clear();
        }
        continue;
      }
      const auto r = live_.on_key(e);
      for (const auto& in : r.inputs) {
        throttle_.handle(in);
        if (in.type == dnt::Input::Type::Press || in.type == dnt::Input::Type::Release) {
          controls_.held[static_cast<int>(in.cab)][static_cast<int>(in.button)] = in.type == dnt::Input::Type::Press;
        }
      }
      if (r.open_prompt) prompt_open_ = true;
      if (r.quit) quit_ = true;
    }
  }

  void read_socket(std::uint32_t now) {
    char buf[4096];
    const ssize_t n = ::recv(connection_.fd(), buf, sizeof buf, 0);
    if (n > 0) {
      const auto len = static_cast<std::size_t>(n);
      if (log_) {
        framer_log_.feed(buf, len,
                         [](void* self, dccex::StringView m) {
                           static_cast<App*>(self)->print_line("<< <" + std::string(m.data(), m.size()) + ">");
                         },
                         this);
      }
      throttle_.receive(buf, len);
      return;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
    on_disconnected(now, n == 0 ? "closed by the other end" : std::strerror(errno));
  }

  void read_script(std::uint32_t now) {
    char buf[4096];
    const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) return;
      stdin_open_ = false;
      return;
    }
    script_buffer_.append(buf, static_cast<std::size_t>(n));
    std::string::size_type pos;
    while ((pos = script_buffer_.find('\n')) != std::string::npos) {
      script_lines_.push_back(script_buffer_.substr(0, pos));
      script_buffer_.erase(0, pos + 1);
    }
    (void)now;
  }

  void run_script_lines(std::uint32_t now) {
    while (!script_lines_.empty() && !quit_ && static_cast<std::int32_t>(now - wait_until_) >= 0) {
      const std::string line = script_lines_.front();
      script_lines_.pop_front();
      const auto c = cli::parse_command(line);
      if (c.kind != cli::Command::Kind::Empty) out("> " + line + "\n");
      execute(c, now);
    }
    if (!stdin_open_) {
      if (!script_buffer_.empty()) {
        script_lines_.push_back(script_buffer_);
        script_buffer_.clear();
        return;
      }
      if (script_lines_.empty() && static_cast<std::int32_t>(now - wait_until_) >= 0) quit_ = true;
    }
  }

  // Waits briefly for the terminal to answer the protocol query.
  bool probe_protocol() {
    out(cli::sequences::kQueryProtocol);
    const std::uint32_t start = now_ms();
    std::vector<cli::KeyEvent> early;
    while (now_ms() - start < kProtocolProbeMs && !decoder_.protocol_supported()) {
      pollfd p{STDIN_FILENO, POLLIN, 0};
      if (::poll(&p, 1, 10) > 0) {
        char buf[256];
        const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
        if (n > 0) decoder_.feed(buf, static_cast<std::size_t>(n), early);
      }
    }
    pending_keys_ = early;
    return decoder_.protocol_supported();
  }

  cli::KeyDecoder decoder_;
  dnt::Throttle throttle_;
  cli::HeldKeys held_;
  cli::LiveKeys live_;
  cli::LineEditor editor_;
  Connection connection_;
  dccex::Framer<> framer_log_;

  bool prompt_open_ = false;
  bool log_ = false;
  bool quit_ = false;
  bool stdin_open_ = true;
  std::vector<cli::KeyEvent> pending_keys_;
  std::string script_buffer_;
  std::deque<std::string> script_lines_;
  std::uint32_t wait_until_ = 0;

  std::uint32_t shown_revision_ = ~0u;
  bool shown_prompt_ = false;
  dnt::Cab shown_cab_ = dnt::Cab::A;
  std::string shown_text_;
  std::string last_printed_status_;
  std::string shown_station_;
  bool display_ = false;
  cli::Controls controls_;
  std::deque<std::string> messages_;
  std::string last_frame_;
  std::string settings_path_;
};

int App::run(int argc, char** argv) {
  std::string host;
  long port = 0;
  settings_path_ = cli::default_settings_path(std::getenv("XDG_CONFIG_HOME"), std::getenv("HOME"));
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--display") {
      display_ = true;
    } else if (arg == "--settings" && i + 1 < argc) {
      settings_path_ = argv[++i];
    } else if (arg == "--host" && i + 1 < argc) {
      host = argv[++i];
    } else if (arg == "--port" && i + 1 < argc) {
      port = std::strtol(argv[++i], nullptr, 10);
    } else if (arg == "--help" || arg == "-h") {
      out("usage: dnt-cli [--host <host> --port <port>] [--settings <file>] [--display]\n"
          "Interactive on a terminal; otherwise reads typed commands from standard input.\n"
          "Settings are kept in " +
          (settings_path_.empty() ? std::string("$HOME/.config/dnt-cli/settings") : settings_path_) +
          " unless --settings names another file.\n"
          "--display draws the throttle's screen and controls full screen (132 x 40 or larger).\n\n");
      out(cli::command_help());
      return 0;
    } else {
      out("unknown argument: " + arg + " (try --help)\n");
      return 2;
    }
  }
  if (host.empty() != (port == 0) || port < 0 || port > 65535) {
    out("--host and --port go together; port 1 to 65535\n");
    return 2;
  }

  signal(SIGPIPE, SIG_IGN);
  signal(SIGTERM, on_signal);
  signal(SIGHUP, on_signal);
  signal(SIGINT, on_signal);

  g_terminal.enter_raw();
  std::atexit(restore_terminal);
  if (display_ && !g_terminal.interactive()) {
    g_terminal.restore();
    out("--display needs a terminal\n");
    return 2;
  }

  if (g_terminal.interactive()) {
    const bool kitty = probe_protocol();
    if (kitty) g_terminal.enable_protocol();
    held_ = cli::HeldKeys(/*infer_releases=*/!kitty, cli::kLiveHeldKeys);
    if (display_) g_terminal.enter_display();
    print_line(kitty ? "keyboard: key releases reported by the terminal"
                     : "keyboard: no key-release reporting; inferring releases from auto-repeat");
    if (!display_) {
      print_line("Up/Down speed, Tab cab, f/n/r direction, h horn, : command, help for more, Ctrl-C quits");
    }
  }

  load_settings_file();

  std::uint32_t now = now_ms();
  throttle_.tick(now);
  if (!host.empty()) {
    connection_.set_target(host, static_cast<std::uint16_t>(port));
    connect_now(now);
  }
  if (!pending_keys_.empty()) on_key_events(pending_keys_, now);
  redraw(true);

  while (!quit_ && !g_stop) {
    now = now_ms();
    throttle_.tick(now);
    if (connection_.retry_due(now)) connect_now(now);

    pollfd fds[2];
    nfds_t count = 0;
    int stdin_index = -1;
    int socket_index = -1;
    if (stdin_open_) {
      fds[count] = {STDIN_FILENO, POLLIN, 0};
      stdin_index = static_cast<int>(count++);
    }
    if (connection_.fd() >= 0) {
      const short events = connection_.state() == Connection::State::Connecting ? POLLOUT : POLLIN;
      fds[count] = {connection_.fd(), events, 0};
      socket_index = static_cast<int>(count++);
    }

    const int ready = ::poll(fds, count, 10);
    now = now_ms();
    throttle_.tick(now);

    if (ready > 0 && socket_index >= 0) {
      const short re = fds[socket_index].revents;
      if (connection_.state() == Connection::State::Connecting && (re & (POLLOUT | POLLERR | POLLHUP))) {
        std::string error;
        if (connection_.finish_connect(error)) {
          on_connected();
        } else {
          print_line("! " + error + "; retrying");
          connection_.wait_to_retry(now);
        }
      } else if (re & (POLLIN | POLLERR | POLLHUP)) {
        read_socket(now);
      }
    }

    if (ready > 0 && stdin_index >= 0 && (fds[stdin_index].revents & (POLLIN | POLLHUP))) {
      if (g_terminal.interactive()) {
        char buf[256];
        const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
        if (n > 0) {
          std::vector<cli::KeyEvent> raw;
          decoder_.feed(buf, static_cast<std::size_t>(n), raw);
          on_key_events(raw, now);
        }
      } else {
        read_script(now);
      }
    }

    if (g_terminal.interactive()) {
      std::vector<cli::KeyEvent> released;
      held_.tick(now, released);
      handle_key_events(released, now);
    } else {
      run_script_lines(now);
    }

    redraw(false);
  }

  connection_.stop();
  g_terminal.restore();
  if (!g_terminal.interactive()) out("bye\n");
  else out("\r\nbye\r\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  App app;
  return app.run(argc, argv);
}
