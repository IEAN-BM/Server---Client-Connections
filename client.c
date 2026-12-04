#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>

// Used when no server is given on the command line. This can be a name such as
// "My-MacBook.local", which keeps working when the server's IP address changes.
#define DEFAULT_SERVER "172.20.10.2"
#define PORT 8080
#define BUFFER_SIZE 1024

int main(int argc, char *argv[])
{
    int sock = 0;
    struct sockaddr_in serv_addr;
    struct addrinfo hints = {0}, *result;
    char buffer[BUFFER_SIZE] = {0};
    char user_input[BUFFER_SIZE] = {0};
    const char *server = argc == 2 ? argv[1] : DEFAULT_SERVER;

    if (argc > 2)
    {
        fprintf(stderr, "Usage: %s [server-name-or-ipv4]\n", argv[0]);
        return EXIT_FAILURE;
    }

    // Create socket
    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0)
    {
        printf("\n Socket creation error \n");
        return -1;
    }

    // Look up the server's current IPv4 address (also accepts a plain IPv4)
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int lookup_error = getaddrinfo(server, NULL, &hints, &result);
    if (lookup_error != 0)
    {
        fprintf(stderr, "Could not find server '%s': %s\n", server, gai_strerror(lookup_error));
        close(sock);
        return EXIT_FAILURE;
    }
    memcpy(&serv_addr, result->ai_addr, sizeof(serv_addr));
    serv_addr.sin_port = htons(PORT);
    freeaddrinfo(result);

    // Connect to server
    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0)
    {
        perror("Connection failed");
        fprintf(stderr, "Could not connect to %s:%d\n", server, PORT);
        close(sock);
        return EXIT_FAILURE;
    }

    printf("Connected to Verification Server.\n\n");

    // Communication loop
    while (1)
    {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t bytes_received = read(sock, buffer, BUFFER_SIZE - 1);

        if (bytes_received <= 0)
        {
            printf("\nServer disconnected.\n");
            break;
        }

        buffer[bytes_received] = '\0';

        // Check response type protocol prefix
        if (strncmp(buffer, "PROMPT ", 7) == 0)
        {
            // Print prompt text (strip prefix)
            printf("%s", buffer + 7);
            fflush(stdout);

            // Read user input from stdin
            if (fgets(user_input, sizeof(user_input), stdin) != NULL)
            {
                send(sock, user_input, strlen(user_input), 0);
            }
        }
        else if (strncmp(buffer, "INFO ", 5) == 0)
        {
            printf("[INFO] %s", buffer + 5);
        }
        else if (strncmp(buffer, "SUCCESS ", 8) == 0)
        {
            printf("\n\033[1;32m[+] %s\033[0m\n", buffer + 8);
            break;
        }
        else if (strncmp(buffer, "FAIL ", 5) == 0)
        {
            printf("\n\033[1;31m[-] %s\033[0m\n", buffer + 5);
            break;
        }
        else
        {
            printf("%s", buffer);
        }
    }

    close(sock);
    return 0;
}
