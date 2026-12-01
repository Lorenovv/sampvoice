OUTPUT_FILE = "sampvoice.so"

COMMON_FLAGS = -D _GLIBCXX_USE_CXX11_ABI=0 -m32 -O3 -Ofast -fPIC -w -DNDEBUG -fpermissive
COMPILE_FLAGS = $(COMMON_FLAGS) -c -idirafter "include"
PRELINK_FLAGS = $(COMMON_FLAGS) -shared -static-libgcc -static-libstdc++

all:
	gcc $(COMPILE_FLAGS) include/pawn/amx/*.h
	g++ $(COMPILE_FLAGS) -std=c++11 include/pawn/*.cpp
	g++ $(COMPILE_FLAGS) -std=c++11 include/raknet/*.cpp
	g++ $(COMPILE_FLAGS) -std=c++17 include/util/*.cpp
	g++ $(COMPILE_FLAGS) -std=c++11 include/ysf/*.cpp
	g++ $(COMPILE_FLAGS) -std=c++17 *.cpp
	g++ $(PRELINK_FLAGS) -o $(OUTPUT_FILE) *.o -lpthread
	strip -s $(OUTPUT_FILE)
	rm -f *.o include/pawn/amx/*.gch
