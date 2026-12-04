#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <pthread.h>

#define PORT 8080
#define BUFFER_SIZE 1024
#define NUM_QUESTIONS 3
#define USERS_FILE "users.txt"

typedef struct {
    char username[32];
    char password[32];
    char answers[NUM_QUESTIONS][64];
} UserRecord;

// Every account answers the same questions. The order here matches the order
// of the answers in USERS_FILE.
const char *questions[NUM_QUESTIONS] = {
    "What is the name of your first pet?",
    "What city were you born in?",
    "What is your favorite food?"
};

// Client threads share USERS_FILE, so hold this lock whenever it is open
pthread_mutex_t users_lock = PTHREAD_MUTEX_INITIALIZER;

void trim_newline(char *str) {
    size_t len = strlen(str);
    while (len > 0 && (str[len - 1] == '\n' || str[len - 1] == '\r')) {
        str[--len] = '\0';
    }
}

// Sends a prompt and reads the reply. A reply too long for buffer becomes an
// empty string, which is never a valid field. Returns 0 if the client is gone.
int send_and_receive(int socket, const char *to_send, char *buffer, size_t buf_size) {
    char reply[BUFFER_SIZE];
    if (send(socket, to_send, strlen(to_send), 0) < 0) return 0;
    ssize_t bytes_read = read(socket, reply, sizeof(reply) - 1);
    if (bytes_read <= 0) return 0;
    reply[bytes_read] = '\0';
    trim_newline(reply);
    if (strlen(reply) >= buf_size) reply[0] = '\0';
    strcpy(buffer, reply);
    return 1;
}

// '|' separates fields and newlines separate users, so neither may be stored
int is_valid_field(const char *str) {
    if (*str == '\0') return 0;
    for (; *str; str++) {
        if (*str == '|' || iscntrl((unsigned char)*str)) return 0;
    }
    return 1;
}

// Parses "username|password|answer1|answer2|answer3". Returns 0 if malformed.
int parse_user(char *line, UserRecord *user) {
    char *fields[2 + NUM_QUESTIONS];
    trim_newline(line);
    for (int i = 0; i < 2 + NUM_QUESTIONS; i++) {
        fields[i] = strsep(&line, "|");
        size_t max = i < 2 ? sizeof(user->username) : sizeof(user->answers[0]);
        if (!fields[i] || !is_valid_field(fields[i]) || strlen(fields[i]) >= max) return 0;
    }
    if (line != NULL) return 0; // Too many fields

    strcpy(user->username, fields[0]);
    strcpy(user->password, fields[1]);
    for (int i = 0; i < NUM_QUESTIONS; i++) {
        strcpy(user->answers[i], fields[2 + i]);
    }
    return 1;
}

// Looks up a username in USERS_FILE. Caller must hold users_lock.
int find_user_locked(const char *username, UserRecord *user) {
    FILE *file = fopen(USERS_FILE, "r");
    if (!file) return 0; // No accounts have been created yet

    char line[BUFFER_SIZE];
    int found = 0;
    while (!found && fgets(line, sizeof(line), file)) {
        found = parse_user(line, user) && strcmp(user->username, username) == 0;
    }
    fclose(file);
    return found;
}

int find_user(const char *username, UserRecord *user) {
    pthread_mutex_lock(&users_lock);
    int found = find_user_locked(username, user);
    pthread_mutex_unlock(&users_lock);
    return found;
}

// Appends a user to USERS_FILE. Returns 1 if saved, 0 if the username is
// already taken, or -1 if the file could not be written.
int save_user(const UserRecord *user) {
    UserRecord existing;
    int result = -1;

    pthread_mutex_lock(&users_lock);
    if (find_user_locked(user->username, &existing)) {
        result = 0;
    } else {
        // 0600: only the account running the server can read the file
        int fd = open(USERS_FILE, O_RDWR | O_CREAT | O_APPEND, 0600);
        FILE *file = fd < 0 ? NULL : fdopen(fd, "a+");
        if (file) {
            // Start a new line if a hand edit removed the final newline
            int needs_newline = fseek(file, -1, SEEK_END) == 0 && fgetc(file) != '\n';
            fseek(file, 0, SEEK_END);
            int ok = fprintf(file, "%s%s|%s", needs_newline ? "\n" : "", user->username, user->password) > 0;
            for (int i = 0; i < NUM_QUESTIONS; i++) {
                ok = fprintf(file, "|%s", user->answers[i]) > 0 && ok;
            }
            ok = fputc('\n', file) != EOF && ok;
            if (fclose(file) == 0 && ok) result = 1;
        } else if (fd >= 0) {
            close(fd);
        }
    }
    if (result == -1) perror("Could not save user to " USERS_FILE);
    pthread_mutex_unlock(&users_lock);
    return result;
}

// Asks for a new account field until the reply can be stored
int prompt_field(int socket, const char *label, char *buffer, size_t buf_size) {
    char prompt[BUFFER_SIZE];
    snprintf(prompt, sizeof(prompt), "PROMPT %s ", label);
    while (send_and_receive(socket, prompt, buffer, buf_size)) {
        if (is_valid_field(buffer)) return 1;
        snprintf(prompt, sizeof(prompt), "PROMPT Must be 1-%zu characters and cannot contain '|'.\n%s ",
                 buf_size - 1, label);
    }
    return 0;
}

// Fisher-Yates shuffle to randomize question order
void shuffle_indices(int *array, int n) {
    for (int i = n - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        int temp = array[i];
        array[i] = array[j];
        array[j] = temp;
    }
}

// CREATE: collect the new user's details and save them
void handle_create(int client_fd) {
    UserRecord user, existing;
    const char *label = "Choose a Username:";

    do {
        if (!prompt_field(client_fd, label, user.username, sizeof(user.username))) return;
        label = "That username is taken.\nChoose a Username:";
    } while (find_user(user.username, &existing));

    if (!prompt_field(client_fd, "Choose a Password:", user.password, sizeof(user.password))) return;
    for (int i = 0; i < NUM_QUESTIONS; i++) {
        if (!prompt_field(client_fd, questions[i], user.answers[i], sizeof(user.answers[i]))) return;
    }

    // save_user checks the username again in case another client just took it
    int saved = save_user(&user);
    const char *msg = saved == 1 ? "SUCCESS Account created! Reconnect and choose LOGIN to sign in.\n"
                    : saved == 0 ? "FAIL That username was just taken. Please try again.\n"
                                 : "FAIL The server could not save your account.\n";
    send(client_fd, msg, strlen(msg), 0);
    if (saved == 1) {
        printf("[Thread %lu] Created account '%s'.\n", (unsigned long)pthread_self(), user.username);
    }
}

// LOGIN: check the password, then the security questions
void handle_login(int client_fd) {
    char input_user[32];
    char input_pass[32];

    // Step 1: Request Username
    if (!send_and_receive(client_fd, "PROMPT Enter Username: ", input_user, sizeof(input_user))) {
        printf("[Thread %lu] Client disconnected during username prompt.\n", (unsigned long)pthread_self());
        return;
    }

    // Step 2: Request Password
    if (!send_and_receive(client_fd, "PROMPT Enter Password: ", input_pass, sizeof(input_pass))) {
        printf("[Thread %lu] Client disconnected during password prompt.\n", (unsigned long)pthread_self());
        return;
    }

    // Find user in the users file
    UserRecord record;
    UserRecord *user = &record;
    if (!find_user(input_user, user) || strcmp(input_pass, user->password) != 0) {
        char *fail_msg = "FAIL Login failed: Invalid username or password.\n";
        send(client_fd, fail_msg, strlen(fail_msg), 0);
        printf("[Thread %lu] Failed login attempt for username: %s\n", (unsigned long)pthread_self(), input_user);
        return;
    }

    printf("[Thread %lu] User '%s' successfully authenticated login.\n", (unsigned long)pthread_self(), user->username);

    // Step 3: Prepare randomized order for questions
    int q_order[NUM_QUESTIONS];
    for (int i = 0; i < NUM_QUESTIONS; i++) {
        q_order[i] = i;
    }
    shuffle_indices(q_order, NUM_QUESTIONS);

    // Step 4: Conduct randomized 3-question identity check
    int correct_count = 0;
    for (int i = 0; i < NUM_QUESTIONS; i++) {
        int q_idx = q_order[i]; // Pick randomized index
        char question_prompt[BUFFER_SIZE];

        if (i == 0) {
            snprintf(question_prompt, sizeof(question_prompt), 
                     "PROMPT Welcome %s! Answer 3 security questions (random order) to verify identity.\n\n[%d/%d] %s ", 
                     user->username, i + 1, NUM_QUESTIONS, questions[q_idx]);
        } else {
            snprintf(question_prompt, sizeof(question_prompt), 
                     "PROMPT [%d/%d] %s ", 
                     i + 1, NUM_QUESTIONS, questions[q_idx]);
        }

        char client_answer[64];
        if (!send_and_receive(client_fd, question_prompt, client_answer, sizeof(client_answer))) {
            printf("[Thread %lu] User '%s' disconnected during verification.\n", (unsigned long)pthread_self(), user->username);
            return;
        }

        if (strcasecmp(client_answer, user->answers[q_idx]) == 0) {
            correct_count++;
        }
    }

    // Evaluate verification result
    if (correct_count == NUM_QUESTIONS) {
        char *success = "SUCCESS Identity verified successfully! Access granted.\n";
        send(client_fd, success, strlen(success), 0);
        printf("[Thread %lu] User '%s' VERIFIED successfully (3/3).\n", (unsigned long)pthread_self(), user->username);
    } else {
        char fail_eval[BUFFER_SIZE];
        snprintf(fail_eval, sizeof(fail_eval), "FAIL Identity verification failed for '%s'. Score: %d/%d correct.\n", user->username, correct_count, NUM_QUESTIONS);
        send(client_fd, fail_eval, strlen(fail_eval), 0);
        printf("[Thread %lu] User '%s' VERIFICATION FAILED (%d/3).\n", (unsigned long)pthread_self(), user->username, correct_count);
    }
}

// Function executed by each client handling thread
void *handle_client_thread(void *arg) {
    int client_fd = *(int *)arg;
    free(arg); // Free dynamically allocated socket descriptor container

    // Seed per-thread random generator with current time + thread ID
    srand((unsigned int)(time(NULL) ^ (unsigned long)pthread_self()));

    printf("[Thread %lu] Handling new client connection on socket %d\n", (unsigned long)pthread_self(), client_fd);

    char command[16];
    const char *prompt = "PROMPT Type LOGIN or CREATE: ";
    while (send_and_receive(client_fd, prompt, command, sizeof(command))) {
        if (strcasecmp(command, "LOGIN") == 0) {
            handle_login(client_fd);
            break;
        }
        if (strcasecmp(command, "CREATE") == 0) {
            handle_create(client_fd);
            break;
        }
        prompt = "PROMPT Unknown request.\nType LOGIN or CREATE: ";
    }

    close(client_fd);
    pthread_exit(NULL);
}

int main() {
    int server_fd;
    struct sockaddr_in address;
    int opt = 1;

    if ((server_fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        perror("Socket creation failed");
        exit(EXIT_FAILURE);
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt))) {
        perror("setsockopt failed");
        exit(EXIT_FAILURE);
    }

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("Bind failed");
        exit(EXIT_FAILURE);
    }

    if (listen(server_fd, 10) < 0) {
        perror("Listen failed");
        exit(EXIT_FAILURE);
    }

    printf("====================================================\n");
    printf(" Multi-threaded Verification Server listening on 0.0.0.0:%d\n", PORT);
    printf(" Accounts are stored in %s.\n", USERS_FILE);
    printf(" Security questions will be served in randomized order.\n");
    printf("====================================================\n");

    while (1) {
        struct sockaddr_in client_addr;
        socklen_t addrlen = sizeof(client_addr);
        int *new_socket = malloc(sizeof(int));
        
        if ((*new_socket = accept(server_fd, (struct sockaddr *)&client_addr, &addrlen)) < 0) {
            perror("Accept failed");
            free(new_socket);
            continue;
        }

        // Spawn thread for simultaneous connection handling
        pthread_t thread_id;
        if (pthread_create(&thread_id, NULL, handle_client_thread, new_socket) != 0) {
            perror("Failed to create thread");
            close(*new_socket);
            free(new_socket);
        } else {
            pthread_detach(thread_id); // Auto-reclaim memory on thread termination
        }
    }

    close(server_fd);
    return 0;
}
