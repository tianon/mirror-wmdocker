PREFIX=/usr/local
XLIBPATH=/usr/X11R6/lib

target=docker
sources=docker.c kde.c icons.c xproperty.c net.c

all: $(target)
	@echo Build Successful

$(target): $(sources:.c=.o)
	$(CC) $(CFLAGS) -L$(XLIBPATH) -lX11 `pkg-config --libs glib-2.0` $^ -o $@

%.o: %.c
	$(CC) -c $(CFLAGS) `pkg-config --cflags glib-2.0` $^

install: all
	install $(target) $(PREFIX)/bin/$(target)

uninstall:
	rm -f $(PREFIX)/$(target)

clean:
	rm -f core *.o .\#* *\~ $(target)
