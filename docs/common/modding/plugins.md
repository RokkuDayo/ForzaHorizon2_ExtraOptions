# Native plugins

Build a Windows x64 DLL. Use the matching header and export the initializer with C linkage and the exact calling convention in the header.

| Target | Header | Initializer |
|---|---|---|
| FH2 and FH2FF | [fh2_plugin.h](../../../fh2/fh2_plugin.h) | `FH2PluginInitialize` |
| FM5 | [fm5_plugin.h](../../../fm5/fm5_plugin.h) | `FM5PluginInitialize` |
| FM6 | [fm6_plugin.h](../../../fm6/fm6_plugin.h) | `FM6PluginInitialize` |
| FH3 | [fh3_plugin.h](../../../fh3/fh3_plugin.h) | `FH3PluginInitialize` |

1. Check the ABI version, context size and target build before using optional fields. FH2FF shares the FH2 export name but has its own game layout.
2. Keep `DllMain` minimal. Use initialization for setup and return failure on unsupported builds. Keep callbacks short and treat frame pointers as borrowed.
3. Place the DLL directly in `my-mod/plugins/`. Restart and check the title log for initialization. Test shutdown and a launch with the mod disabled.

For working examples compare [FH2 Weather Control](../../../fh2/plugins/weather-control) with [FH2FF Weather Control](../../../fh2ff/plugins/weather-control). See the [callback reference](../../fh2/PLUGIN_API.md). Only install DLLs you trust. They execute inside the game process.


Build the [FH2 example](../../../examples/plugins/hello_plugin.c) from the source root with `cl /nologo /LD /O2 /MT /Ifh2 examples\plugins\hello_plugin.c /link /OUT:HelloPlugin.dll`.
