CC = gcc
CFLAGS = -Wall

all: server client

server: server.c server_functions.c train_functions.c user_functions.c
	$(CC) $(CFLAGS) server.c server_functions.c train_functions.c user_functions.c -o server

client: client.c
	$(CC) $(CFLAGS) client.c -o client

clean:
	rm -f server client
