# On a PC this builds the tests; with xsdk's toolchain file, as tools/build.sh does, the console's .xex files.
cmake_minimum_required(VERSION 3.25)
project(xtreme360-controllers VERSION 0.1.1 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 17)
set(warnings -Wall -Wextra -Werror)

set(pad src/pad/gip.c src/pad/hid.c src/pad/profile.c)

if(XSDK)
	# The driver, which stays loaded while games run.
	add_library(controllers OBJECT driver/detour.c driver/main.c driver/memory.c driver/trampolines.S driver/unlock.c driver/usb.c driver/usbd.c driver/xinput.c ${pad})
	target_include_directories(controllers PRIVATE src driver)
	target_compile_options(controllers PRIVATE $<$<COMPILE_LANGUAGE:C>:${warnings}>)
	xsdk_add_plugin(controllers BASE 0x91480000)
else()
	enable_testing()
	add_compile_options(${warnings} -Wconversion -O1 -fsanitize=address,undefined -fno-sanitize-recover)
	add_link_options(-fsanitize=address,undefined)
	add_executable(test_pad tests/test_pad.cpp ${pad})
	target_include_directories(test_pad PRIVATE src)
	add_test(NAME pad COMMAND test_pad)
	add_executable(test_usb tests/test_usb.cpp driver/usb.c ${pad})
	target_include_directories(test_usb PRIVATE src driver)
	add_test(NAME usb COMMAND test_usb)
endif()
