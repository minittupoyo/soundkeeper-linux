VERSION := 1.0.0
PREFIX ?= $(HOME)/.local
PKGS := libpipewire-0.3 libsystemd

CXXFLAGS ?= -O2
CXXFLAGS += -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -DVERSION='"$(VERSION)"'
CXXFLAGS += $(shell pkg-config --cflags $(PKGS))
LDLIBS := $(shell pkg-config --libs $(PKGS))

SRCS := $(wildcard src/*.cpp)

soundkeeper: $(SRCS) $(wildcard src/*.hpp)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(SRCS) -o $@ $(LDLIBS)

install: soundkeeper
	install -Dm755 soundkeeper $(DESTDIR)$(PREFIX)/bin/soundkeeper
	install -Dm644 contrib/soundkeeper.service $(DESTDIR)$(HOME)/.config/systemd/user/soundkeeper.service

clean:
	rm -f soundkeeper

.PHONY: install clean
