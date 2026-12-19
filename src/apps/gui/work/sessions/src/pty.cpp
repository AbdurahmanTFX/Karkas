#include "kk/gui/pty.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "kk/base/error.hpp"
extern char** environ;
#endif

namespace kk::gui {

namespace {

// Output the GUI has not taken yet: past this the I/O thread stops reading, and the program waits (as in any terminal
// nobody reads).
constexpr std::size_t kHeld = 8u << 20;

}  // namespace

// The part both platforms share: the buffers and the state, guarded by one mutex.
struct PtyShared {
  mutable std::mutex mu;
  std::condition_variable room;  // the GUI took output: the I/O thread may read again
  std::string out;               // from the program
  std::string in;                // to the program
  bool ended = false;            // no more output will come
  int code = -1;
  std::atomic<bool> stop{false};
  std::function<void()> wake;
  std::string program;
};

#ifndef _WIN32

struct Pty::Impl : PtyShared {
  int master = -1;
  int pipe_r = -1, pipe_w = -1;  // wakes the I/O thread: something to write, or stop
  std::atomic<pid_t> pid{-1};
  std::thread io;

  void poke() const {
    if (pipe_w >= 0) {
      const char c = 1;
      [[maybe_unused]] auto n = ::write(pipe_w, &c, 1);
    }
  }

  void run() {
    char buf[64 * 1024];
    std::string sending;
    for (;;) {
      if (stop) break;
      {
        std::unique_lock lock(mu);
        if (sending.empty()) sending.swap(in);
        // Too much output waits for the GUI: read again when it took some (or when we are stopped).
        room.wait(lock, [&] { return stop || out.size() < kHeld; });
      }
      if (stop) break;
      pollfd fds[2] = {{master, static_cast<short>(POLLIN | (sending.empty() ? 0 : POLLOUT)), 0}, {pipe_r, POLLIN, 0}};
      int r = ::poll(fds, 2, -1);
      if (r < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if ((fds[1].revents & POLLIN) != 0) {
        char drain[64];
        while (::read(pipe_r, drain, sizeof drain) > 0) {
        }
      }
      if ((fds[0].revents & POLLOUT) != 0 && !sending.empty()) {
        ssize_t n = ::write(master, sending.data(), sending.size());
        if (n > 0) sending.erase(0, static_cast<std::size_t>(n));
      }
      if ((fds[0].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
        ssize_t n = ::read(master, buf, sizeof buf);
        if (n > 0) {
          std::lock_guard lock(mu);
          out.append(buf, static_cast<std::size_t>(n));
        } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
          break;  // EIO: every program of the terminal closed it
        }
        if (wake) wake();
      }
    }
    // The program ended (or we were stopped): its exit code, when it is there.
    int status = 0;
    int code_now = -1;
    for (int i = 0; i < 50 && pid > 0; ++i) {
      const pid_t p = pid;
      if (::waitpid(p, &status, WNOHANG) == p) {
        code_now = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
        pid = -1;
        break;
      }
      if (stop) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    {
      std::lock_guard lock(mu);
      ended = true;
      code = code_now;
    }
    if (wake) wake();
  }

  ~Impl() {
    stop = true;
    if (const pid_t p = pid; p > 0) ::kill(-p, SIGHUP);  // the shell and what it started in this terminal
    room.notify_all();
    poke();
    if (io.joinable()) io.join();
    if (const pid_t p = pid; p > 0) {
      bool gone = false;
      for (int i = 0; i < 20 && !gone; ++i) {
        gone = ::waitpid(p, nullptr, WNOHANG) == p;
        if (!gone) std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      if (!gone) {
        ::kill(-p, SIGKILL);
        ::waitpid(p, nullptr, 0);
      }
    }
    for (int fd : {master, pipe_r, pipe_w}) {
      if (fd >= 0) ::close(fd);
    }
  }
};

std::string default_shell() {
  if (const char* s = std::getenv("SHELL"); s != nullptr && *s != '\0' && ::access(s, X_OK) == 0) return s;
  if (const passwd* pw = ::getpwuid(::getuid()); pw != nullptr && pw->pw_shell != nullptr && *pw->pw_shell != '\0') return pw->pw_shell;
  return "/bin/sh";
}

Result<std::unique_ptr<Pty>> Pty::start(PtyOptions o) {
  auto d = std::make_unique<Impl>();
  if (o.argv.empty()) o.argv = {default_shell()};
  d->program = o.argv.front();
  d->wake = std::move(o.wake);
  // Everything the child needs is made here: between fork and exec only calls that allocate nothing.
  std::vector<std::string> env;
  auto set = [&](const std::string& kv) {
    const auto eq = kv.find('=');
    const std::string name = kv.substr(0, eq == std::string::npos ? kv.size() : eq + 1);
    std::erase_if(env, [&](const std::string& e) { return e.starts_with(name); });
    env.push_back(kv);
  };
  for (char** e = environ; e != nullptr && *e != nullptr; ++e) env.emplace_back(*e);
  set("TERM=xterm-256color");
  set("COLORTERM=truecolor");
  set("TERM_PROGRAM=karkas");
  std::error_code ec;
  const auto cwd = o.cwd.empty() ? std::filesystem::current_path(ec) : o.cwd;
  set("PWD=" + cwd.string());
  for (const auto& kv : o.env) set(kv);
  std::vector<char*> envp;
  for (auto& e : env) envp.push_back(e.data());
  envp.push_back(nullptr);
  std::vector<char*> argv;
  for (auto& a : o.argv) argv.push_back(a.data());
  argv.push_back(nullptr);
  const std::string dir = cwd.string();

  d->master = ::posix_openpt(O_RDWR | O_NOCTTY);
  if (d->master < 0) return kk::fail("pty", std::string("posix_openpt: ") + std::strerror(errno));
  if (::grantpt(d->master) != 0 || ::unlockpt(d->master) != 0) return kk::fail("pty", std::string("grantpt: ") + std::strerror(errno));
  const char* slave_name = ::ptsname(d->master);
  if (slave_name == nullptr) return kk::fail("pty", "ptsname failed");
  // Opened here, before the child: a terminal nobody has opened yet reads as hung up.
  const int s = ::open(slave_name, O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (s < 0) return kk::fail("pty", std::string("open ") + slave_name + ": " + std::strerror(errno));
  ::fcntl(d->master, F_SETFD, FD_CLOEXEC);
  ::fcntl(d->master, F_SETFL, ::fcntl(d->master, F_GETFL) | O_NONBLOCK);
  winsize ws{};
  ws.ws_row = static_cast<unsigned short>(std::max(1, o.rows));
  ws.ws_col = static_cast<unsigned short>(std::max(1, o.cols));
  ::ioctl(d->master, TIOCSWINSZ, &ws);
  int p[2];
  if (::pipe(p) != 0) {
    ::close(s);
    return kk::fail("pty", std::string("pipe: ") + std::strerror(errno));
  }
  d->pipe_r = p[0];
  d->pipe_w = p[1];
  for (int fd : p) {
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
  }

  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(s);
    return kk::fail("pty", std::string("fork: ") + std::strerror(errno));
  }
  if (pid == 0) {
    // The child: its own session, the terminal as its controlling one and as stdin, stdout and stderr.
    ::setsid();
#ifdef TIOCSCTTY
    ::ioctl(s, TIOCSCTTY, 0);
#endif
    ::dup2(s, 0);
    ::dup2(s, 1);
    ::dup2(s, 2);
#if defined(__linux__) && defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34)
    ::close_range(3, ~0U, 0);  // nothing of Karkas (sockets, files) goes to the shell
#else
    if (s > 2) ::close(s);
#endif
    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    for (int sig : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD, SIGTSTP, SIGTTIN, SIGTTOU}) ::sigaction(sig, &dfl, nullptr);
    sigset_t none;
    sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    if (::chdir(dir.c_str()) != 0) {
      [[maybe_unused]] int r = ::chdir("/");
    }
    environ = envp.data();
    ::execvp(argv[0], argv.data());
    const char msg[] = "karkas: the program of the terminal did not start\r\n";
    [[maybe_unused]] auto n = ::write(2, msg, sizeof msg - 1);
    ::_exit(127);
  }
  ::close(s);  // the child has it: when every program of the terminal closed it, reading says so
  d->pid = pid;
  auto* raw = d.get();
  d->io = std::thread([raw] { raw->run(); });
  return std::unique_ptr<Pty>(new Pty(std::move(d)));
}

void Pty::set_size(int rows, int cols) {
  winsize ws{};
  ws.ws_row = static_cast<unsigned short>(std::max(1, rows));
  ws.ws_col = static_cast<unsigned short>(std::max(1, cols));
  if (d_->master >= 0) ::ioctl(d_->master, TIOCSWINSZ, &ws);  // the kernel sends SIGWINCH to the program
}

void Pty::write(std::string_view bytes) {
  if (bytes.empty()) return;
  {
    std::lock_guard lock(d_->mu);
    d_->in.append(bytes);
  }
  d_->poke();
}

#else  // Windows: ConPTY (Windows 10 1809 and later), looked up at run time

namespace {

using HPCON_ = void*;
using CreatePC = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, HPCON_*);
using ResizePC = HRESULT(WINAPI*)(HPCON_, COORD);
using ClosePC = void(WINAPI*)(HPCON_);
constexpr DWORD_PTR kAttrPseudoConsole = 0x00020016;  // PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE

struct ConPty {
  CreatePC create = nullptr;
  ResizePC resize = nullptr;
  ClosePC close = nullptr;
};

const ConPty& conpty() {
  static const ConPty f = [] {
    ConPty c;
    if (HMODULE k = ::GetModuleHandleW(L"kernel32.dll"); k != nullptr) {
      c.create = reinterpret_cast<CreatePC>(reinterpret_cast<void*>(::GetProcAddress(k, "CreatePseudoConsole")));
      c.resize = reinterpret_cast<ResizePC>(reinterpret_cast<void*>(::GetProcAddress(k, "ResizePseudoConsole")));
      c.close = reinterpret_cast<ClosePC>(reinterpret_cast<void*>(::GetProcAddress(k, "ClosePseudoConsole")));
    }
    return c;
  }();
  return f;
}

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::wstring quote(const std::wstring& a) {
  if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
  std::wstring q = L"\"";
  for (wchar_t c : a) {
    if (c == L'"') q += L'\\';
    q += c;
  }
  return q + L"\"";
}

}  // namespace

struct Pty::Impl : PtyShared {
  std::mutex pc_mu;  // not `mu`: closing the console waits until its output was read, and the reader takes `mu`
  HPCON_ pc = nullptr;
  HANDLE to_child = nullptr;    // we write the keys here
  HANDLE from_child = nullptr;  // its screen comes from here
  PROCESS_INFORMATION proc{};
  std::thread reader, writer;
  std::condition_variable has_input;

  void poke() { has_input.notify_all(); }

  void close_console() {
    std::lock_guard lock(pc_mu);
    if (pc != nullptr && conpty().close != nullptr) conpty().close(pc);  // the reader then reads the end
    pc = nullptr;
  }

  ~Impl() {
    stop = true;
    room.notify_all();
    has_input.notify_all();
    if (writer.joinable()) writer.join();
    if (proc.hProcess != nullptr) ::TerminateProcess(proc.hProcess, 1);
    close_console();
    if (reader.joinable()) reader.join();
    for (HANDLE h : {to_child, from_child, proc.hProcess, proc.hThread}) {
      if (h != nullptr) ::CloseHandle(h);
    }
  }
};

std::string default_shell() {
  if (const char* s = std::getenv("COMSPEC"); s != nullptr && *s != '\0') return s;
  return "cmd.exe";
}

Result<std::unique_ptr<Pty>> Pty::start(PtyOptions o) {
  const auto& f = conpty();
  if (f.create == nullptr) return kk::fail("pty", "this Windows has no pseudo console (Windows 10 1809 or later is needed)");
  auto d = std::make_unique<Impl>();
  if (o.argv.empty()) o.argv = {default_shell()};
  d->program = o.argv.front();
  d->wake = std::move(o.wake);
  HANDLE in_read = nullptr, out_write = nullptr;
  if (!::CreatePipe(&in_read, &d->to_child, nullptr, 0) || !::CreatePipe(&d->from_child, &out_write, nullptr, 0)) {
    return kk::fail("pty", "CreatePipe failed");
  }
  COORD size{static_cast<SHORT>(std::max(1, o.cols)), static_cast<SHORT>(std::max(1, o.rows))};
  HRESULT hr = f.create(size, in_read, out_write, 0, &d->pc);
  ::CloseHandle(in_read);
  ::CloseHandle(out_write);
  if (FAILED(hr)) return kk::fail("pty", "CreatePseudoConsole failed");

  SIZE_T bytes = 0;
  ::InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
  std::vector<char> attrs(bytes);
  auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
  if (!::InitializeProcThreadAttributeList(list, 1, 0, &bytes) ||
      !::UpdateProcThreadAttribute(list, 0, kAttrPseudoConsole, d->pc, sizeof(d->pc), nullptr, nullptr)) {
    return kk::fail("pty", "the pseudo console could not be given to the program");
  }
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.lpAttributeList = list;
  std::wstring cmd;
  for (const auto& a : o.argv) cmd += (cmd.empty() ? L"" : L" ") + quote(wide(a));
  // The environment: this process's, with TERM and the options' variables on top (a block of NAME=value\0 ... \0).
  std::vector<std::wstring> env;
  if (wchar_t* block = ::GetEnvironmentStringsW(); block != nullptr) {
    for (const wchar_t* p = block; *p != L'\0'; p += std::wcslen(p) + 1) env.emplace_back(p);
    ::FreeEnvironmentStringsW(block);
  }
  auto set = [&](const std::string& kv) {
    const std::wstring w = wide(kv);
    const auto eq = w.find(L'=');
    const std::wstring name = w.substr(0, eq == std::wstring::npos ? w.size() : eq + 1);
    std::erase_if(env, [&](const std::wstring& e) { return _wcsnicmp(e.c_str(), name.c_str(), name.size()) == 0; });
    env.push_back(w);
  };
  set("TERM=xterm-256color");
  set("TERM_PROGRAM=karkas");
  for (const auto& kv : o.env) set(kv);
  std::wstring env_block;
  for (const auto& e : env) env_block += e + L'\0';
  env_block += L'\0';
  const std::wstring dir = o.cwd.wstring();
  BOOL ok = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                             env_block.data(), dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &d->proc);
  ::DeleteProcThreadAttributeList(list);
  if (!ok) return kk::fail("pty", "the program of the terminal did not start: " + o.argv.front());

  auto* raw = d.get();
  d->reader = std::thread([raw] {
    char buf[64 * 1024];
    for (;;) {
      {
        std::unique_lock lock(raw->mu);
        raw->room.wait(lock, [&] { return raw->stop || raw->out.size() < kHeld; });
      }
      // Stopped, it still reads to the end: closing the console waits for that.
      DWORD n = 0;
      if (!::ReadFile(raw->from_child, buf, sizeof buf, &n, nullptr) || n == 0) break;
      if (raw->stop) continue;
      {
        std::lock_guard lock(raw->mu);
        raw->out.append(buf, n);
      }
      if (raw->wake) raw->wake();
    }
    DWORD code = 0;
    ::WaitForSingleObject(raw->proc.hProcess, 200);
    const bool known = ::GetExitCodeProcess(raw->proc.hProcess, &code) && code != STILL_ACTIVE;
    {
      std::lock_guard lock(raw->mu);
      raw->ended = true;
      raw->code = known ? static_cast<int>(code) : -1;
    }
    if (raw->wake) raw->wake();
  });
  // Writes the keys; when the program ended, closes its console, so the reader sees the end of its output.
  d->writer = std::thread([raw] {
    for (;;) {
      std::string sending;
      {
        std::unique_lock lock(raw->mu);
        raw->has_input.wait_for(lock, std::chrono::milliseconds(250), [&] { return raw->stop || !raw->in.empty(); });
        if (raw->stop) break;
        sending.swap(raw->in);
      }
      if (sending.empty()) {
        if (::WaitForSingleObject(raw->proc.hProcess, 0) == WAIT_OBJECT_0) {
          raw->close_console();
          break;
        }
        continue;
      }
      DWORD n = 0;
      for (std::size_t at = 0; at < sending.size(); at += n) {
        if (!::WriteFile(raw->to_child, sending.data() + at, static_cast<DWORD>(sending.size() - at), &n, nullptr)) return;
      }
    }
  });
  return std::unique_ptr<Pty>(new Pty(std::move(d)));
}

void Pty::set_size(int rows, int cols) {
  std::lock_guard lock(d_->pc_mu);
  if (d_->pc != nullptr && conpty().resize != nullptr) {
    conpty().resize(d_->pc, COORD{static_cast<SHORT>(std::max(1, cols)), static_cast<SHORT>(std::max(1, rows))});
  }
}

void Pty::write(std::string_view bytes) {
  if (bytes.empty()) return;
  {
    std::lock_guard lock(d_->mu);
    d_->in.append(bytes);
  }
  d_->poke();
}

#endif

Pty::Pty(std::unique_ptr<Impl> impl) : d_(std::move(impl)) {}
Pty::~Pty() = default;

std::string Pty::read(std::size_t limit) {
  std::string got;
  {
    std::lock_guard lock(d_->mu);
    if (d_->out.size() <= limit) {
      got.swap(d_->out);
    } else {
      got = d_->out.substr(0, limit);
      d_->out.erase(0, limit);
    }
  }
  d_->room.notify_all();
  return got;
}

bool Pty::has_output() const {
  std::lock_guard lock(d_->mu);
  return !d_->out.empty();
}

bool Pty::ended() const {
  std::lock_guard lock(d_->mu);
  return d_->ended && d_->out.empty();
}

int Pty::exit_code() const {
  std::lock_guard lock(d_->mu);
  return d_->code;
}

const std::string& Pty::program() const { return d_->program; }

}  // namespace kk::gui
