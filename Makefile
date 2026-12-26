CXX      := g++
CXXFLAGS := -std=c++11 -O2 -Wall -Wextra
LDFLAGS  := -lwinmm -lshell32

TARGET   := bmp.exe
SRC      := bmp.cpp

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS)

clean:
	rm -f $(TARGET)