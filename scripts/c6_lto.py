"""Use type-checked GCC LTO for C6 application and Arduino objects."""

Import('env')

# PlatformIO parses a bare -flto in build_flags as a compile flag only.
# Its pinned Espressif platform already selects gcc-ar/gcc-ranlib, so keep
# those LTO-aware tools and explicitly enable the plugin for the final link.
env.Append(CCFLAGS=['-flto'], LINKFLAGS=['-flto', '-Werror=lto-type-mismatch'])


def rename_neopixel_implementation(build_env, node):
    # The pinned NeoPixel 1.15.2 C++ espShow declaration uses uint16_t pin,
    # while esp.c defines uint8_t pin (and bool rather than uint8_t type).
    # Rename only that implementation; C6NeoPixelAbi.cpp supplies the typed
    # public adapter. Keep vendor sources intact and LTO type errors enabled.
    return build_env.Object(node, CPPDEFINES=list(build_env['CPPDEFINES']) +
                           [('espShow', 'fanargb_neopixel_esp_show')])


env.AddBuildMiddleware(rename_neopixel_implementation, '*Adafruit NeoPixel/esp.c')
