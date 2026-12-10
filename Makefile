# tSIP CardDAV plugin (plugin interface v2) - command line build
#
# Usage (MinGW, e.g. Code::Blocks 25.03 bundled GCC 14.2 32-bit):
#   mingw32-make              release build -> bin/Release/CardDAV.dll
#   mingw32-make CONFIG=debug debug build   -> bin/Debug/CardDAV.dll
#   mingw32-make clean
# or build.bat (sets MinGW path, runs make, checks DLL).
# Built DLL is copied to tSIP Debug_Build\phone and Release_Build\phone (copy_to_tsip.bat).

# recipes use cmd.exe syntax regardless of sh.exe being in PATH
SHELL = cmd.exe

CONFIG ?= release

CXX = g++

SOURCES = \
	main.cpp \
	Config.cpp \
	VCard.cpp \
	CardDav.cpp \
	Index.cpp \
	Sync.cpp \
	Page.cpp \
	SettingsDialog.cpp \
	ContactDialog.cpp

# tSIP source tree (sibling directory): plugin interface header and jsoncpp
TSIP_ROOT = ../tSIP
TSIP_PHONE_DIR = $(TSIP_ROOT)/tSIP/phone
JSONCPP_DIR = $(TSIP_ROOT)/jsoncpp

JSON_SOURCES = \
	$(JSONCPP_DIR)/src/lib_json/json_reader.cpp \
	$(JSONCPP_DIR)/src/lib_json/json_value.cpp \
	$(JSONCPP_DIR)/src/lib_json/json_writer.cpp

CXXFLAGS = -std=c++17 -Wall -Wextra -I$(JSONCPP_DIR)/include -I$(TSIP_PHONE_DIR) -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601
LDFLAGS = -shared -static -Wl,--add-stdcall-alias
# read-only plugin: WinHTTP for CardDAV, crypt32 for DPAPI (password)
LIBS = -lwinhttp -lcrypt32 -lcomctl32 -lgdi32 -luser32 -lshell32

ifeq ($(CONFIG),debug)
	OUTDIR = bin/Debug
	OBJDIR = obj/Debug
	CXXFLAGS += -g
else
	OUTDIR = bin/Release
	OBJDIR = obj/Release
	CXXFLAGS += -Os
	LDFLAGS += -s
endif

TARGET = $(OUTDIR)/CardDAV.dll
# marks successful copy to tSIP - copy is retried if it failed (e.g. DLL locked by running tSIP)
COPY_STAMP = $(OUTDIR)/copied_to_tsip.stamp
OBJECTS = $(addprefix $(OBJDIR)/,$(SOURCES:.cpp=.o)) $(addprefix $(OBJDIR)/,$(JSON_SOURCES:.cpp=.o))

# create directory (cmd.exe syntax, backslashes)
mkdir_p = if not exist "$(subst /,\,$(1))" mkdir "$(subst /,\,$(1))"

.PHONY: all clean

all: $(TARGET) $(COPY_STAMP)

$(COPY_STAMP): $(TARGET)
	call copy_to_tsip.bat $(TARGET)
	@echo.> "$(subst /,\,$@)"

$(TARGET): $(OBJECTS) $(OBJDIR)/version.o
	@$(call mkdir_p,$(OUTDIR))
	$(CXX) $(LDFLAGS) -o $@ $(OBJECTS) $(OBJDIR)/version.o $(LIBS)

# version information resource (version.rc)
$(OBJDIR)/version.o: version.rc
	@$(call mkdir_p,$(OBJDIR))
	windres -O coff $< -o $@

# bundled third-party jsoncpp: do not report its (harmless) unused parameter warnings
$(OBJDIR)/$(JSONCPP_DIR)/%.o: CXXFLAGS += -Wno-unused-parameter

$(OBJDIR)/%.o: %.cpp
	@$(call mkdir_p,$(dir $@))
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

clean:
	-@if exist obj rmdir /s /q obj
	-@if exist bin rmdir /s /q bin

-include $(OBJECTS:.o=.d)
