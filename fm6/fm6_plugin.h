#pragma once
#include "fh2/fh2_plugin.h"

// FM6 plugins use the existing version-1 ABI with title-specific export names.
// Export BOOL FM6PluginInitialize(const FM6PluginContext *context), optionally
// BOOL FM6PluginDatabaseUpdate(const FM6PluginDatabaseFrame *frame).
// The FM6 context reports Title ID 64F9397E's image size (0x1fc8000).
// FH2PluginVehicleUpdate/flash callbacks are not available on the FM6 profile.
typedef FH2PluginContext FM6PluginContext;
typedef FH2PluginDatabaseFrame FM6PluginDatabaseFrame;
typedef FH2PluginInitializeFn FM6PluginInitializeFn;
typedef FH2PluginDatabaseUpdateFn FM6PluginDatabaseUpdateFn;
