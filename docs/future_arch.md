facade.go <- getters and setters, start include
types/
|- app.h
|- styles.h
|- buttons.h
|- inputs.h
engine/
|- shared/ <- global dependencies
|- windows/ <- windows dependencies for daemon
|- linux/ <- linux dependencies for daemon
|- windows_daemon.c
|- linux_daemon.c
|- darwin_daemon.c
|- iphone_daemon.c
|- android_daemon.c