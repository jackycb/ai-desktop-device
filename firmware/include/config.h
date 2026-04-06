#ifndef CONFIG_H_WRAPPER
#define CONFIG_H_WRAPPER

// Local config overrides (not tracked by git)
// Copy config.example.h to config_local.h and edit your settings
#if __has_include("config_local.h")
    #include "config_local.h"
#else
    #warning "config_local.h not found, using config.example.h defaults. Copy config.example.h to config_local.h and edit."
    #include "config.example.h"
#endif

#endif // CONFIG_H_WRAPPER
