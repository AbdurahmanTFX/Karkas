#include "own_modules.hpp"

#include <set>
#include <string_view>

namespace kk::shop {

namespace {

using Names = std::set<std::string_view>;

Names names_in(std::string_view text) {
  Names out;
  while (!text.empty()) {
    const auto end = text.find(' ');
    if (end != 0) out.insert(text.substr(0, end));
    if (end == std::string_view::npos) break;
    text.remove_prefix(end + 1);
  }
  return out;
}

// sys.stdlib_module_names of Python 3.14, and what 3.12 and 3.13 had besides. pytest runs the tests.
constexpr std::string_view kPython =
    "__future__ _abc _aix_support _android_support _apple_support _ast _ast_unparse _asyncio _bisect _blake2 _bz2 _codecs _codecs_cn _codecs_hk "
    "_codecs_iso2022 _codecs_jp _codecs_kr _codecs_tw _collections _collections_abc _colorize _compat_pickle _contextvars _csv _ctypes _curses "
    "_curses_panel _datetime _dbm _decimal _elementtree _frozen_importlib _frozen_importlib_external _functools _gdbm _hashlib _heapq _hmac _imp "
    "_interpchannels _interpqueues _interpreters _io _ios_support _json _locale _lsprof _lzma _markupbase _md5 _multibytecodec _multiprocessing "
    "_opcode _opcode_metadata _operator _osx_support _overlapped _pickle _posixshmem _posixsubprocess _py_abc _py_warnings _pydatetime "
    "_pydecimal _pyio _pylong _pyrepl _queue _random _remote_debugging _scproxy _sha1 _sha2 _sha3 _signal _sitebuiltins _socket _sqlite3 _sre "
    "_ssl _stat _statistics _string _strptime _struct _suggestions _symtable _sysconfig _thread _threading_local _tkinter _tokenize _tracemalloc "
    "_types _typing _uuid _warnings _weakref _weakrefset _winapi _wmi _zoneinfo _zstd abc annotationlib antigravity argparse array ast asyncio "
    "atexit base64 bdb binascii bisect builtins bz2 cProfile calendar cmath cmd code codecs codeop collections colorsys compileall compression "
    "concurrent configparser contextlib contextvars copy copyreg csv ctypes curses dataclasses datetime dbm decimal difflib dis doctest email "
    "encodings ensurepip enum errno faulthandler fcntl filecmp fileinput fnmatch fractions ftplib functools gc genericpath getopt getpass "
    "gettext glob graphlib grp gzip hashlib heapq hmac html http idlelib imaplib importlib inspect io ipaddress itertools json keyword linecache "
    "locale logging lzma mailbox marshal math mimetypes mmap modulefinder msvcrt multiprocessing netrc nt ntpath nturl2path numbers opcode "
    "operator optparse os pathlib pdb pickle pickletools pkgutil platform plistlib poplib posix posixpath pprint profile pstats pty pwd "
    "py_compile pyclbr pydoc pydoc_data pyexpat queue quopri random re readline reprlib resource rlcompleter runpy sched secrets select "
    "selectors shelve shlex shutil signal site smtplib socket socketserver sqlite3 sre_compile sre_constants sre_parse ssl stat statistics "
    "string stringprep struct subprocess symtable sys sysconfig syslog tabnanny tarfile tempfile termios textwrap this threading time timeit "
    "tkinter token tokenize tomllib trace traceback tracemalloc tty turtle turtledemo types typing unicodedata unittest urllib uuid venv "
    "warnings wave weakref webbrowser winreg winsound wsgiref xml xmlrpc zipapp zipfile zipimport zlib zoneinfo "
    "aifc asynchat asyncore audioop cgi cgitb chunk crypt distutils imghdr imp lib2to3 mailcap msilib nis nntplib ossaudiodev pipes smtpd sndhdr spwd sunau telnetlib uu xdrlib "
    "pytest";

// module.builtinModules of Node 26; those with "node:" before them need no list.
constexpr std::string_view kNode =
    "_http_agent _http_client _http_common _http_incoming _http_outgoing _http_server _tls_common _tls_wrap assert assert/strict async_hooks "
    "buffer child_process cluster console constants crypto dgram diagnostics_channel dns dns/promises domain events fs fs/promises http http2 "
    "https inspector inspector/promises module net os path path/posix path/win32 perf_hooks process punycode querystring readline "
    "readline/promises repl stream stream/consumers stream/promises stream/web string_decoder sys timers timers/promises tls trace_events tty "
    "url util util/types v8 vm wasi worker_threads zlib ";

constexpr std::string_view kCpp =
    // C++26 and what stands beside it
    "algorithm any array atomic barrier bit bitset charconv chrono codecvt compare complex concepts condition_variable contracts coroutine debugging "
    "deque exception execution expected filesystem flat_map flat_set format forward_list fstream functional future generator hazard_pointer "
    "initializer_list inplace_vector iomanip ios iosfwd iostream istream iterator latch limits linalg list locale map mdspan memory memory_resource "
    "meta mutex new numbers numeric optional ostream print queue random ranges ratio rcu regex scoped_allocator semaphore set shared_mutex simd "
    "source_location span spanstream sstream stack stacktrace stdexcept stdfloat stop_token streambuf string string_view strstream syncstream "
    "system_error text_encoding thread tuple type_traits typeindex typeinfo unordered_map unordered_set utility valarray variant vector version "
    "cassert ccomplex cctype cerrno cfenv cfloat cinttypes ciso646 climits clocale cmath csetjmp csignal cstdalign cstdarg cstdbool cstddef cstdint "
    "cstdio cstdlib cstring ctgmath ctime cuchar cwchar cwctype "
    // C
    "assert.h complex.h ctype.h errno.h fenv.h float.h inttypes.h iso646.h limits.h locale.h math.h setjmp.h signal.h stdalign.h stdarg.h stdatomic.h "
    "stdbit.h stdbool.h stdckdint.h stddef.h stdint.h stdio.h stdlib.h stdnoreturn.h string.h tgmath.h threads.h time.h uchar.h wchar.h wctype.h "
    // POSIX, and what Linux and macOS add
    "aio.h alloca.h arpa/inet.h cpio.h dirent.h dlfcn.h endian.h err.h execinfo.h fcntl.h fmtmsg.h fnmatch.h ftw.h getopt.h glob.h grp.h iconv.h "
    "ifaddrs.h langinfo.h libgen.h malloc.h memory.h monetary.h mqueue.h ndbm.h net/if.h netdb.h netinet/in.h netinet/ip.h netinet/tcp.h nl_types.h "
    "paths.h poll.h pthread.h pty.h pwd.h regex.h sched.h search.h semaphore.h spawn.h strings.h stropts.h syslog.h sysexits.h tar.h termios.h "
    "ulimit.h unistd.h utime.h utmpx.h wordexp.h features.h link.h elf.h byteswap.h "
    // Windows
    "windows.h winsock2.h ws2tcpip.h ws2def.h ws2ipdef.h windef.h winbase.h winuser.h wingdi.h winnt.h winreg.h winerror.h winnls.h shellapi.h shlobj.h "
    "shlobj_core.h shlwapi.h shobjidl.h objbase.h ole2.h oleauto.h combaseapi.h comdef.h commctrl.h commdlg.h psapi.h tlhelp32.h dbghelp.h bcrypt.h "
    "wincrypt.h ntstatus.h iphlpapi.h mswsock.h mmsystem.h timeapi.h processthreadsapi.h synchapi.h fileapi.h handleapi.h errhandlingapi.h "
    "io.h direct.h conio.h process.h tchar.h share.h crtdbg.h intrin.h sal.h dwmapi.h uxtheme.h windowsx.h versionhelpers.h "
    // of the compilers
    "immintrin.h emmintrin.h xmmintrin.h smmintrin.h tmmintrin.h nmmintrin.h pmmintrin.h wmmintrin.h x86intrin.h arm_neon.h arm_sve.h cpuid.h cxxabi.h "
    "TargetConditionals.h AvailabilityMacros.h "
    // the tests
    "doctest/doctest.h";
// Whole folders of the system.
constexpr std::string_view kSystem[] = {"sys/", "linux/", "asm/", "mach/", "mach-o/", "machine/", "bits/", "ext/", "experimental/", "CoreFoundation/", "CoreServices/"};

}  // namespace

bool of_python(std::string_view module) {
  static const Names all = names_in(kPython);
  return all.contains(module.substr(0, module.find('.')));
}

bool of_node(std::string_view module) {
  static const Names all = names_in(kNode);
  return all.contains(module);
}

bool of_cpp(std::string_view header) {
  static const Names all = names_in(kCpp);
  if (all.contains(header)) return true;
  for (const auto folder : kSystem) {
    if (header.starts_with(folder)) return true;
  }
  return false;
}

}  // namespace kk::shop
