"""Runs the plugin on a Python sqlite3 connection, with the same code as in the game.

The tests and tools/engine_power.py use this. It loads the library that
"build.py /path/to/zig --native" makes. If that library is missing or older than
the source, it builds it with the zig that FH2_ZIG or PATH names.

FH2_SQLITE_LIB names another SQLite library for the plugin, such as a build of
3.6.19 (the version of the game).
"""
import collections
import ctypes
import ctypes.util
import os
import runpy
import shutil
import sqlite3
import subprocess
import sys
import tempfile
from pathlib import Path

PLUGIN = Path(__file__).resolve().parent
sys.path.insert(0, str(PLUGIN))

OK, ABORTED, FAILED = 'ok', 'aborted', 'failed'

LOG = ctypes.CFUNCTYPE(None, ctypes.c_char_p)
PREPARE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int,
                           ctypes.POINTER(ctypes.c_void_p), ctypes.c_void_p)


class Context(ctypes.Structure):  # FH2PluginContext in sdk/fh2_plugin.h
    _fields_ = [('size', ctypes.c_uint32), ('api_version', ctypes.c_uint32), ('adapter', ctypes.c_uint32),
                ('game_image_size', ctypes.c_uint32), ('game_image', ctypes.c_void_p),
                ('plugin_module', ctypes.c_void_p), ('plugins_directory', ctypes.c_void_p),
                ('plugin_path', ctypes.c_void_p), ('extra_options_version', ctypes.c_char_p), ('log_utf8', LOG)]


class Frame(ctypes.Structure):  # FH2PluginDatabaseFrame
    _fields_ = [('size', ctypes.c_uint32), ('api_version', ctypes.c_uint32), ('database', ctypes.c_void_p),
                ('prepare', ctypes.c_void_p), ('step', ctypes.c_void_p), ('finalize', ctypes.c_void_p),
                ('column_int64', ctypes.c_void_p)]


# initialized: the answer of FH2PluginInitialize; returned: one answer for each update;
# lines: the log; live: allocations that the plugin did not free (None on Windows)
Run = collections.namedtuple('Run', 'initialized returned lines live')


class PluginError(Exception):
    """The plugin library cannot be built or loaded."""


def table_exists(con, name):
    return con.execute('SELECT COUNT(*) FROM sqlite_master WHERE name = ? COLLATE NOCASE', (name,)).fetchone()[0] > 0


def library_path():
    """The native plugin library, built or rebuilt when the source is newer."""
    name = runpy.run_path(str(PLUGIN / 'build.py'))['native_name']()
    library = PLUGIN / 'build' / 'native' / name
    sources = list(PLUGIN.glob('src/*.zig')) + [PLUGIN / 'sdk' / 'native_host.c', PLUGIN / 'build.py']
    if library.is_file() and library.stat().st_mtime >= max(source.stat().st_mtime for source in sources):
        return library
    zig = os.environ.get('FH2_ZIG') or shutil.which('zig')
    if not zig:
        raise PluginError('Build the plugin library first: python build.py /path/to/zig --native')
    result = subprocess.run([sys.executable, str(PLUGIN / 'build.py'), zig, '--native'], capture_output=True, text=True)
    if result.returncode != 0:
        raise PluginError('The plugin library did not build:\n' + result.stdout + result.stderr)
    return library


def sqlite_library():
    """The SQLite library that the plugin calls: FH2_SQLITE_LIB, or the one that Python uses."""
    path = os.environ.get('FH2_SQLITE_LIB')
    if not path:
        import _sqlite3
        path = getattr(_sqlite3, '__file__', None)  # its functions come from the SQLite that it links
        if not path or not hasattr(ctypes.CDLL(path), 'sqlite3_prepare_v2'):
            path = ctypes.util.find_library('sqlite3')
    if not path:
        raise PluginError('No SQLite library was found. Set FH2_SQLITE_LIB to its path.')
    library = ctypes.CDLL(str(path))
    library.sqlite3_open.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)]
    library.sqlite3_close.argtypes = [ctypes.c_void_p]
    library.sqlite3_libversion.restype = ctypes.c_char_p
    library.sqlite3_prepare_v2.argtypes = PREPARE._argtypes_
    return library


_loaded = {}


def _plugin():
    path = library_path()
    if path not in _loaded:
        library = ctypes.CDLL(str(path))
        library.FH2PluginInitialize.argtypes = [ctypes.POINTER(Context)]
        library.FH2PluginDatabaseUpdate.argtypes = [ctypes.POINTER(Frame)]
        if hasattr(library, 'ep_host_live_allocations'):
            library.ep_host_live_allocations.restype = ctypes.c_longlong
        _loaded[path] = library
    return _loaded[path]


def _utf16(text):
    data = (text + '\0').encode('utf-16-le')
    return ctypes.create_string_buffer(data, len(data))


def run_plugin(con, settings=None, updates=1, fail_sql=None, sql_log=None, frame_size=None, api_version=1,
               context_version=1):
    """Initialize the plugin and give it the database of `con`; `con` then holds the result.

    settings     INI keys and values; on other systems than Windows they become EP_TEST_<Key>,
                 so EP_TEST_TICKMS and EP_TEST_FAILALLOC can also go here
    fail_sql     the database refuses a statement that contains this text, or one of these texts
    sql_log      a list that receives every statement that the plugin prepares
    frame_size, api_version, context_version   wrong values, to test the checks
    """
    settings = dict(settings or {})
    plugin, sqlite = _plugin(), sqlite_library()
    lines = []
    log = LOG(lambda message: lines.append(message.decode('utf-8', 'replace').rstrip('\r\n')))

    def address(function):
        return ctypes.cast(function, ctypes.c_void_p).value

    prepare = address(sqlite.sqlite3_prepare_v2)
    failing = (fail_sql,) if isinstance(fail_sql, str) else tuple(fail_sql or ())
    wrapper = None
    if failing or sql_log is not None:
        def checked(db, sql, length, statement, tail):
            text = ctypes.string_at(sql).decode('utf-8', 'replace')
            if sql_log is not None:
                sql_log.append(text)
            if any(part in text for part in failing):
                statement[0] = None
                return 1  # SQLITE_ERROR
            return sqlite.sqlite3_prepare_v2(db, sql, length, statement, tail)
        wrapper = PREPARE(checked)
        prepare = address(wrapper)

    con.commit()
    saved = dict(os.environ)
    with tempfile.TemporaryDirectory(prefix='engine_power_') as folder:
        path = os.path.join(folder, 'database')
        disk = sqlite3.connect(path)
        con.backup(disk)
        disk.close()
        dll = os.path.join(folder, 'EO_EnginePower.dll')  # the plugin reads the INI beside this path
        with open(os.path.join(folder, 'EO_EnginePower.ini'), 'w', encoding='utf-8') as ini:
            ini.write('[EnginePower]\n' + ''.join('%s=%s\n' % item for item in settings.items()))
        plugin_path = _utf16(dll)
        database = ctypes.c_void_p()
        try:
            for key, value in settings.items():
                os.environ['EP_TEST_' + key] = str(value)
            context = Context(size=ctypes.sizeof(Context), api_version=context_version,
                              plugin_path=ctypes.addressof(plugin_path), log_utf8=log)
            initialized = bool(plugin.FH2PluginInitialize(ctypes.byref(context)))
            returned = []
            if initialized:
                if sqlite.sqlite3_open(os.fsencode(path), ctypes.byref(database)) != 0:
                    raise PluginError('SQLite %s cannot open the database' % sqlite.sqlite3_libversion().decode())
                frame = Frame(size=ctypes.sizeof(Frame) if frame_size is None else frame_size,
                              api_version=api_version, database=database, prepare=prepare,
                              step=address(sqlite.sqlite3_step), finalize=address(sqlite.sqlite3_finalize),
                              column_int64=address(sqlite.sqlite3_column_int64))
                for _ in range(updates):
                    if hasattr(plugin, 'ep_host_reset'):
                        plugin.ep_host_reset()
                    returned.append(bool(plugin.FH2PluginDatabaseUpdate(ctypes.byref(frame))))
        finally:
            if database:
                sqlite.sqlite3_close(database)
            os.environ.clear()
            os.environ.update(saved)
        disk = sqlite3.connect(path)
        disk.backup(con)
        disk.close()
    live = plugin.ep_host_live_allocations() if hasattr(plugin, 'ep_host_live_allocations') else None
    return Run(initialized, returned, lines, live)


def outcome(run):
    """(OK, None), or (ABORTED or FAILED, (None, step, log line)) from the log of a run."""
    for line in run.lines:
        for start, status in (("A check failed in the step '", ABORTED),
                              ("A database statement failed in the step '", FAILED),
                              ("There is not enough memory for the step '", FAILED)):
            if start in line:
                return status, (None, line.split(start, 1)[1].split("'", 1)[0], line)
    if not run.initialized or not all(run.returned):
        return FAILED, (None, None, '\n'.join(run.lines))
    return OK, None


def run_model(con):
    """Make the power tables (SortSwaps=0)."""
    return outcome(run_plugin(con, {'SortSwaps': 0}))


def run_sort(con, strongest_first=True):
    """Order the engine swaps.

    The plugin does nothing on a database that has its power table, so this drops
    the public tables first. The plugin then makes them again and sorts.
    """
    con.execute('DROP TABLE IF EXISTS FH2_EnginePower')
    con.execute('DROP TABLE IF EXISTS FH2_EnginePowerOption')
    return outcome(run_plugin(con, {'StrongestFirst': int(strongest_first)}))
