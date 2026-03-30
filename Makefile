CC      = gcc
CFLAGS  = -Wall -Wextra -std=c99 -pedantic
TARGET  = departures
SRC     = departures.c

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC)

run: $(TARGET)
	./$(TARGET) routes.txt

clean:
	rm -f $(TARGET)
