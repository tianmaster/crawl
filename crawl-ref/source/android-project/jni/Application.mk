# Uncomment this if you're using STL in your project
# See CPLUSPLUS-SUPPORT.html in the NDK documentation for more information
APP_STL := c++_shared

APP_ABI := arm64-v8a
APP_OPTIM := release

APP_CFLAGS := -fexceptions
APP_CXXFLAGS := -frtti -std=c++11 $(APP_CFLAGS)

# Use response files to avoid Windows command-line length limits
APP_SHORT_COMMANDS := true
