CC = gcc
STD = -std=gnu89
WARNINGS = -Wall -Wextra -Wno-format-truncation -Wno-format-overflow
WARNINGS += -Wno-cast-function-type
DEFINES = -D _DEFAULT_SOURCE
DEFINES = -D _GNU_SOURCE

DEFINES_D = $(DEFINES)
DEFINES_D += -D __DEBUG__

OPTIMIZE = -O3 -funroll-loops -fstrict-aliasing
OPTIMIZE += -fstack-protector-strong
MARCH = -march=native
MTUNE = -mtune=native

CC_FLAGS = $(STD)
CC_FLAGS += $(WARNINGS)
CC_FLAGS += $(DEFINES)
CC_FLAGS += $(OPTIMIZE)
CC_FLAGS += $(MARCH)
CC_FLAGS += $(MTUNE)

CC_FLAGS_D = $(STD)
CC_FLAGS_D += $(WARNINGS)
CC_FLAGS_D += $(DEFINES_D)

CC_FLAGS_T = $(CC_FLAGS_D)
CC_FLAGS_T += -Wno-unused-variable


FILES = ArgParser.o ConfigParser.o Pod.o State.o



FILES_D = ArgParser_d.o ConfigParser_d.o Pod_d.o State_d.o


FILES_M = timer_event powerstatus_event process_event public_ip_event
FILES_M += print_mod process_mod processoutput_mod network_mod log_mod
FILES_M += smtp_mod


all: libpodomation.so 

debug: libpodomation_d.so 



dir:
	mkdir -p bin/

dir_mod:
	mkdir -p Modules/

clean: dir dir_mod
	rm -rf bin
	rm -rf Modules

install:
	cp bin/libpodomation.so /usr/lib/

install_debug: 
	cp bin/libpodomation_d.so /usr/lib/

install_headers:
	rm -rf /usr/include/Podomation/
	mkdir -p /usr/include/Podomation
	find . -type f -name "*.h" -exec install -D {} /usr/include/Podomation/{} \;
	mv /usr/include/Podomation/Src/* /usr/include/Podomation/
	rm -rf /usr/include/Podomation/Src



server: dir
	$(CC) -o bin/podomation Src/Main.c -lpodomation -lpodnet $(CC_FLAGS)

server_debug: dir
	$(CC) -g -o bin/podomation_d Src/Main.c -lpodomation_d -lpodnet_d $(CC_FLAGS_D)



libpodomation.so: dir $(FILES)
	$(CC) -shared -fPIC -s -o bin/libpodomation.so bin/*.o -pthread -lpodnet $(CC_FLAGS)
	rm bin/*.o

libpodomation_d.so: dir $(FILES_D)
	$(CC) -g -shared -fPIC -o bin/libpodomation_d.so bin/*_d.o -pthread -lpodnet_d $(CC_FLAGS_D)
	rm bin/*.o


modules: dir_mod $(FILES_M)


# EVENT MODULES
timer_event:
	$(CC) -g -shared -fPIC Src/Modules/TimerEvent.c -o Modules/TimerEvent -lpodnet_d -lpodomation_d

powerstatus_event:
	$(CC) -g -shared -fPIC Src/Modules/PowerStatusEvent.c -o Modules/PowerStatusEvent -lpodnet_d -lpodomation_d

process_event:
	$(CC) -g -shared -fPIC Src/Modules/ProcessEvent.c -o Modules/ProcessEvent -lpodnet_d -lpodomation_d

public_ip_event:
	$(CC) -g -shared -fPIC Src/Modules/PublicIpEvent.c -o Modules/PublicIpEvent -lpodnet_d -lpodomation_d


# MODULES

print_mod: 
	$(CC) -g -shared -fPIC Src/Modules/Print.c -o Modules/Print -lpodnet_d -lpodomation_d

process_mod: 
	$(CC) -g -shared -fPIC Src/Modules/Process.c -o Modules/Process -lpodnet_d -lpodomation_d

processoutput_mod:
	$(CC) -g -shared -fPIC Src/Modules/ProcessOutput.c -o Modules/ProcessOutput -lpodnet_d -lpodomation_d

network_mod: 
	$(CC) -g -shared -fPIC Src/Modules/Network.c -o Modules/Network -lpodnet_d -lpodomation_d

log_mod: 
	$(CC) -g -shared -fPIC Src/Modules/Log.c -o Modules/Log -lpodnet_d -lpodomation_d

smtp_mod:
	$(CC) -g -shared -fPIC Src/Modules/Smtp.c -o Modules/Smtp -lpodnet_d -lpodomation_d


# Components

ArgParser.o:
	$(CC) -fPIC -c -o bin/ArgParser.o Src/Config/ArgParser.c -lpodnet $(CC_FLAGS)

ArgParser_d.o:
	$(CC) -g -fPIC -c -o bin/ArgParser_d.o Src/Config/ArgParser.c -lpodnet_d $(CC_FLAGS_D)


ConfigParser.o:
	$(CC) -fPIC -c -o bin/ConfigParser.o Src/Config/ConfigParser.c -lpodnet $(CC_FLAGS)

ConfigParser_d.o:
	$(CC) -g -fPIC -c -o bin/ConfigParser_d.o Src/Config/ConfigParser.c -lpodnet_d $(CC_FLAGS_D)


Pod.o:
	$(CC) -fPIC -c -o bin/Pod.o Src/Pod/Pod.c -lpodnet $(CC_FLAGS)

Pod_d.o:
	$(CC) -g -fPIC -c -o bin/Pod_d.o Src/Pod/Pod.c -lpodnet_d $(CC_FLAGS_D)


State.o:
	$(CC) -fPIC -c -o bin/State.o Src/State/State.c -lpodnet $(CC_FLAGS)

State_d.o:
	$(CC) -g -fPIC -c -o bin/State_d.o Src/State/State.c -lpodnet_d $(CC_FLAGS_D)
