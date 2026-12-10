#include "net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>
#include <pthread.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/select.h>
#include <unistd.h>
#endif

static socket_t sock;
static char response[MAX_FRAME + 1];
static char username[64];
static pthread_mutex_t response_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t response_cond = PTHREAD_COND_INITIALIZER;
static pthread_t receiver_id;
static int awaiting_response, response_ready, connection_alive = 1;
static int stdin_closed;

static void *receiver_thread(void *arg) {
    (void)arg;
    char incoming[MAX_FRAME + 1];
    while (recv_frame(sock, incoming, sizeof(incoming))) {
        if (!strncmp(incoming, "EVENT|AUTO_SCORE|", 17)) {
            char room[64]; int score, total;
            if (sscanf(incoming, "EVENT|AUTO_SCORE|%63[^|]|%d|%d", room, &score, &total) == 3) {
                printf("\n[Time up] Room %s was automatically graded. You answered %d/%d questions correctly.\n", room, score, total);
                fflush(stdout);
            }
            continue;
        }
        pthread_mutex_lock(&response_mutex);
        if (awaiting_response) {
            memcpy(response, incoming, strlen(incoming) + 1);
            response_ready = 1;
            pthread_cond_signal(&response_cond);
        }
        pthread_mutex_unlock(&response_mutex);
    }
    pthread_mutex_lock(&response_mutex);
    connection_alive = 0;
    pthread_cond_broadcast(&response_cond);
    pthread_mutex_unlock(&response_mutex);
    return NULL;
}

static void ask(const char *label, char *out, size_t cap) {
    printf("%s", label); fflush(stdout);
    if (!fgets(out, (int)cap, stdin)) { out[0] = 0; stdin_closed = 1; return; }
    out[strcspn(out, "\r\n")] = 0;
}
static int ask_until(const char *label, char *out, size_t cap, long long end_at) {
    long long left = end_at - (long long)time(NULL);
    if (left <= 0) return 0;
    printf("%s", label); fflush(stdout);
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD ms = left > 86400 ? 86400000u : (DWORD)(left * 1000);
    if (WaitForSingleObject(input, ms) != WAIT_OBJECT_0) return 0;
#else
    fd_set fds; FD_ZERO(&fds); FD_SET(STDIN_FILENO, &fds);
    struct timeval timeout = {(long)left, 0};
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &timeout) <= 0) return 0;
#endif
    if (!fgets(out, (int)cap, stdin)) { stdin_closed = 1; return 0; }
    out[strcspn(out, "\r\n")] = 0;
    return 1;
}
static int request(const char *message) {
    pthread_mutex_lock(&response_mutex);
    awaiting_response = 1; response_ready = 0;
    pthread_mutex_unlock(&response_mutex);
    if (!send_frame(sock, message)) {
        fprintf(stderr, "Connection to the server was lost.\n"); return 0;
    }
    pthread_mutex_lock(&response_mutex);
    while (!response_ready && connection_alive) pthread_cond_wait(&response_cond, &response_mutex);
    int ok = response_ready;
    awaiting_response = 0;
    pthread_mutex_unlock(&response_mutex);
    if (!ok) fprintf(stderr, "Connection to the server was lost.\n");
    return ok;
}
static const char *state_label(const char *state) {
    if (!strcmp(state, "WAITING")) return "Waiting";
    if (!strcmp(state, "RUNNING")) return "Running";
    if (!strcmp(state, "FINISHED")) return "Finished";
    return "Unknown";
}
/* Count Vietnamese UTF-8 display cells, including decomposed accent marks. */
static size_t text_width(const char *s) {
    size_t width = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned code = *p++;
        int extra = 0;
        if (code >= 0xC2 && code <= 0xDF) { code &= 31; extra = 1; }
        else if (code >= 0xE0 && code <= 0xEF) { code &= 15; extra = 2; }
        else if (code >= 0xF0 && code <= 0xF4) { code &= 7; extra = 3; }
        while (extra-- > 0 && (*p & 0xC0) == 0x80) code = (code << 6) | (*p++ & 63);
        if (!(code >= 0x300 && code <= 0x36F)) ++width;
    }
    return width;
}
static void cell(const char *text, size_t width) {
    fputs(text, stdout);
    size_t used = text_width(text);
    while (used++ < width) putchar(' ');
    fputs("  ", stdout);
}
static void show_response(void) {
    static const struct { const char *reason, *text; } errors[] = {
        {"BAD_REQUEST", "Invalid request. Check the name, question count, and duration."},
        {"TOO_MANY_FIELDS", "The request contains too many fields."},
        {"UNKNOWN_COMMAND", "This operation is not supported."},
        {"LOGIN_REQUIRED", "Please log in before performing this operation."},
        {"CREDENTIALS", "The username or password is incorrect."},
        {"ALREADY_LOGGED_IN", "This account is already logged in on another connection."},
        {"FORBIDDEN", "You do not have permission to perform this operation."},
        {"NOT_PARTICIPANT", "You have not joined this room, or the room does not exist."},
        {"ROOM_NOT_FOUND", "The room is not found."},
        {"PRACTICE_NOT_FOUND", "The practice session is not found for your account."},
        {"USER_EXISTS", "This username is already taken."},
        {"ROOM_EXISTS", "This room name is already taken. Please choose another name."},
        {"ROOM_NOT_WAITING", "The room has already started or finished. It cannot be joined or started again."},
        {"ROOM_FULL", "The room is full (32 participants)."},
        {"NO_PARTICIPANTS", "No participants have joined. Wait for at least one participant before starting."},
        {"NOT_RUNNING", "The room is not running."},
        {"EXAM_CLOSED", "The exam has not started, was submitted, has expired, or the question number is invalid."},
        {"PRACTICE_CLOSED", "The practice session or question is closed, invalid, or does not belong to your account."},
        {"RESULT_NOT_READY", "Your result is not ready yet."},
        {"ROOM_NOT_FINISHED", "The room has not finished. Results are not available yet."},
        {"NOT_ENOUGH_QUESTIONS", "The question bank does not contain enough questions. Please request fewer questions."},
        {"DB", "A database operation failed. Please check the server."},
        {"PASSWORD_HASH", "The password could not be processed. Please try again later."}
    };
    if (!strncmp(response, "ERR|", 4)) {
        for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i)
            if (!strcmp(response + 4, errors[i].reason)) {
                printf("Notice: %s\n", errors[i].text); return;
            }
        puts("The server could not complete the request."); return;
    }
    int correct, total;
    const char *score = NULL;
    int practice_score = !strncmp(response, "SCORE|PRACTICE|", 15);
    if (practice_score) score = response + 15;
    else if (!strncmp(response, "SCORE|", 6)) score = response + 6;
    else if (!strncmp(response, "FINISHED|", 9)) score = response + 9;
    if (score && sscanf(score, "%d|%d", &correct, &total) == 2) {
        printf("\n=== %s RESULT ===\nYou answered %d/%d questions correctly.\nYour answers have been graded and the result has been saved.\n",
               practice_score ? "PRACTICE" : "EXAM", correct, total);
        return;
    }
    if (!strcmp(response, "OK|REGISTERED")) puts("Registration successful. Please log in to continue.");
    else if (!strcmp(response, "OK|LOGOUT")) puts("You have been logged out.");
    else if (!strcmp(response, "OK|ANSWER_SAVED")) puts("Your answer has been saved.");
    else if (!strcmp(response, "WAITING")) puts("The room has not started. Waiting for the owner...");
    else if (!strncmp(response, "STATUS|PRACTICE|RUNNING|", 24)) {
        long long end_at = 0; sscanf(response + 24, "%lld", &end_at);
        long long left = end_at - (long long)time(NULL);
        printf("Practice is running. Time remaining: %lld seconds.\n", left > 0 ? left : 0);
    } else if (!strncmp(response, "STATUS|", 7)) {
        char state[24]; long long end_at;
        if (sscanf(response + 7, "%23[^|]|%lld", state, &end_at) == 2)
            printf("Room status: %s.\n", state_label(state));
        else puts("The room status could not be read.");
    } else puts("The server response could not be read.");
}
static int ok(const char *prefix) {
    if (strncmp(response, prefix, strlen(prefix))) {
        show_response(); return 0;
    }
    return 1;
}
static int clean(const char *s, size_t max) {
    if (!valid_field(s, max)) {
        printf("Enter 1 to %zu UTF-8 bytes without pipes or control characters.\n", max);
        return 0;
    }
    return 1;
}
static void register_user(void) {
    char user[64], pass[160], msg[320];
    puts("\n=== REGISTER ACCOUNT ===");
    ask("Username: ", user, sizeof(user));
    ask("Password: ", pass, sizeof(pass));
    if (!clean(user, 32) || !clean(pass, 128)) return;
    snprintf(msg, sizeof(msg), "REGISTER|%s|%s", user, pass);
    if (request(msg)) show_response();
}
static void login_user(void) {
    char user[64], pass[160], msg[320];
    puts("\n=== LOGIN ===");
    ask("Username: ", user, sizeof(user)); ask("Password: ", pass, sizeof(pass));
    if (!clean(user, 32) || !clean(pass, 128)) return;
    snprintf(msg, sizeof(msg), "LOGIN|%s|%s", user, pass);
    if (request(msg) && ok("OK|LOGIN")) {
        snprintf(username, sizeof(username), "%s", user);
        printf("Login successful. Welcome, %s!\n", username);
    }
}
static void list_rooms(void) {
    if (!request("LIST|ROOMS") || !ok("ROOMS")) return;
    struct { char name[64], state[24], owner[64]; int count, duration; } rows[100];
    int size = 0;
    size_t name_width = text_width("Room name"), owner_width = text_width("Owner");
    char *line = strchr(response, '\n');
    while (line) {
        ++line; char *next = strchr(line, '\n');
        if (next) *next = 0;
        if (size < 100 && sscanf(line, "R|%63[^|]|%23[^|]|%d|%d|%63[^|]",
            rows[size].name, rows[size].state, &rows[size].count,
            &rows[size].duration, rows[size].owner) == 5) {
            size_t nw = text_width(rows[size].name), ow = text_width(rows[size].owner);
            if (nw > name_width) name_width = nw;
            if (ow > owner_width) owner_width = ow;
            ++size;
        }
        line = next;
    }
    puts("\n=== ROOM LIST ===");
    if (!size) { puts("No rooms are available."); return; }
    cell("Room name", name_width); cell("Status", 14);
    cell("Questions", 9); cell("Duration (s)", 13); cell("Owner", owner_width); putchar('\n');
    for (int i = 0; i < size; ++i) {
        char count[16], duration[16];
        snprintf(count, sizeof(count), "%d", rows[i].count);
        snprintf(duration, sizeof(duration), "%d", rows[i].duration);
        cell(rows[i].name, name_width); cell(state_label(rows[i].state), 14);
        cell(count, 9); cell(duration, 13); cell(rows[i].owner, owner_width); putchar('\n');
    }
    puts("Use the room name in the first column to join, start, or view results.");
}
static void create_room(void) {
    char name[64], count[16], duration[16], msg[160];
    puts("\n=== CREATE ROOM ===");
    ask("Room name: ", name, sizeof(name));
    ask("Questions (1-50, limited by the question bank): ", count, sizeof(count));
    ask("Duration in seconds (10-86400): ", duration, sizeof(duration));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "CREATE|ROOM|%s|%s|%s", name, count, duration);
    if (request(msg) && ok("OK|ROOM|WAITING"))
        printf("Room created successfully!\nRoom name: %s\nQuestions: %s   Duration: %s seconds\n"
               "Status: Waiting. Wait for participants to join, then select Start room.\n",
               name, count, duration);
}
static void start_room(void) {
    char name[64], msg[100]; puts("\n=== START ROOM ===");
    ask("Name of the room you created: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "START|ROOM|%s", name);
    if (request(msg) && ok("OK|STARTED"))
        printf("Room %s has started. The timer is running and the exam is available to waiting participants.\n", name);
}
static void show_results(void) {
    char name[64], msg[100]; puts("\n=== VIEW ROOM RESULTS ===");
    ask("Room name: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "RESULTS|ROOM|%s", name);
    if (!request(msg) || !ok("RESULTS")) return;
    struct { char user[64]; int correct, total, automatic; } rows[32];
    int size = 0;
    size_t width = text_width("Account");
    char *line = strchr(response, '\n');
    while (line) {
        ++line; char *next = strchr(line, '\n');
        if (next) *next = 0;
        if (size < 32 && sscanf(line, "R|%63[^|]|%d|%d|%d", rows[size].user,
            &rows[size].correct, &rows[size].total, &rows[size].automatic) == 4) {
            size_t used = text_width(rows[size].user);
            if (used > width) width = used;
            ++size;
        }
        line = next;
    }
    printf("\nROOM RESULTS: %s\n", name);
    if (!size) { puts("No results are available."); return; }
    cell("Account", width); cell("Correct/Total", 13); puts("Submission");
    for (int i = 0; i < size; ++i) {
        char score[32]; snprintf(score, sizeof(score), "%d/%d", rows[i].correct, rows[i].total);
        cell(rows[i].user, width); cell(score, 13);
        puts(rows[i].automatic ? "Automatic (time expired)" : "Early submission");
    }
}
typedef struct {
    char text[208], a[108], b[108], c[108], d[108];
    char selected;
} Question;
static Question questions[50];

static void print_question(int pos, const Question *q) {
    printf("\n%d. %s\n A. %s\n B. %s\n C. %s\n D. %s\n",
           pos, q->text, q->a, q->b, q->c, q->d);
    if (q->selected) printf("Saved answer: %c\n", q->selected);
    else puts("Saved answer: Not answered");
}
static int parse_question(char *line, Question *q) {
    char *v[8]; int n = 0;
    v[n++] = line;
    for (char *p = line; *p; ++p) if (*p == '|') { *p = 0; if (n == 8) return 0; v[n++] = p + 1; }
    if ((n != 7 && n != 8) || strcmp(v[0], "Q")) return 0;
    snprintf(q->text, sizeof(q->text), "%s", v[2]);
    snprintf(q->a, sizeof(q->a), "%s", v[3]);
    snprintf(q->b, sizeof(q->b), "%s", v[4]);
    snprintf(q->c, sizeof(q->c), "%s", v[5]);
    snprintf(q->d, sizeof(q->d), "%s", v[6]);
    q->selected = n == 8 && strlen(v[7]) == 1 && strchr("ABCD", v[7][0]) ? v[7][0] : 0;
    return 1;
}
static void exam_menu(const char *name, char *payload) {
    char *first = strchr(payload, '\n');
    if (first) *first = 0;
    char room[64]; long long end_at; int count;
    if (sscanf(payload, "EXAM|%63[^|]|%lld|%d", room, &end_at, &count) != 3 || count < 1 || count > 50) {
        puts("The exam information could not be read."); return;
    }
    memset(questions, 0, sizeof(questions));
    int loaded = 0;
    for (char *line = first ? first + 1 : NULL; line && *line; ) {
        char *next = strchr(line, '\n');
        if (next) *next = 0;
        if (loaded < count && parse_question(line, &questions[loaded])) ++loaded;
        line = next ? next + 1 : NULL;
    }
    if (loaded != count) { puts("The received exam is incomplete."); return; }
    printf("\n=== EXAM: %s ===\n", name);
    for (int i = 0; i < count; ++i) print_question(i + 1, &questions[i]);
    puts("\nEXAM INSTRUCTIONS\n"
         "- Enter a question number and press Enter to select it.\n"
         "- Enter A, B, C, or D and press Enter to save your answer.\n"
         "- Select a question again to change your answer before submission or expiry.\n"
         "- Enter s to submit, or r to refresh the status.\n"
         "- When time expires, the server automatically grades saved answers.");
    char input[32], choice[12], msg[160];
    for (; !stdin_closed;) {
        snprintf(msg, sizeof(msg), "STATUS|ROOM|%s", name);
        if (!request(msg)) return;
        if (!strncmp(response, "SCORE|", 6)) { show_response(); return; }
        if (strncmp(response, "STATUS|RUNNING|", 15)) { show_response(); return; }
        long long remaining = end_at - (long long)time(NULL);
        if (remaining < 0) remaining = 0;
        printf("\nRoom: %s   Questions: %d   Time remaining: %lld seconds\n", name, count, remaining);
        for (int i = 0; i < count; ++i)
            printf("%d. %s [%c]\n", i + 1, questions[i].text, questions[i].selected ? questions[i].selected : '-');
        if (!ask_until("Enter a question number to answer/change, s to submit, or r to refresh: ", input, sizeof(input), end_at)) {
            snprintf(msg, sizeof(msg), "STATUS|ROOM|%s", name);
            puts("\nTime is up.");
            if (request(msg)) show_response();
            return;
        }
        if (!strcmp(input, "r")) continue;
        if (!strcmp(input, "s")) {
            if (!ask_until("Submit now? Answers cannot be changed after submission (y/n): ", choice, sizeof(choice), end_at)) continue;
            if (strcmp(choice, "y")) continue;
            snprintf(msg, sizeof(msg), "SUBMIT|ROOM|%s", name);
            if (!request(msg)) return;
            if (!strncmp(response, "SCORE|", 6)) { show_response(); return; }
            show_response(); continue;
        }
        char *end; long x = strtol(input, &end, 10);
        if (!*input || *end || x < 1 || x > count) { printf("Enter a question number from 1 to %d.\n", count); continue; }
        print_question((int)x, &questions[x - 1]);
        if (!ask_until("Answer A/B/C/D: ", choice, sizeof(choice), end_at)) continue;
        if (strlen(choice) != 1 || !strchr("ABCDabcd", choice[0])) { puts("Enter one answer: A, B, C, or D."); continue; }
        char answer = (char)toupper((unsigned char)choice[0]);
        snprintf(msg, sizeof(msg), "ANSWER|ROOM|%s|%ld|%c", name, x, answer);
        if (!request(msg)) return;
        if (ok("OK|ANSWER_SAVED")) {
            questions[x - 1].selected = answer;
            printf("Answer %c saved for question %ld.\n", answer, x);
        }
    }
}
static void join_room(void) {
    char name[64], msg[100]; puts("\n=== JOIN ROOM ===");
    ask("Room name: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "JOIN|ROOM|%s", name);
    if (!request(msg) || !ok("OK|JOINED")) return;
    printf("Joined room %s. Waiting for the owner to start...\n", name);
    snprintf(msg, sizeof(msg), "AWAIT|ROOM|%s", name);
    for (;;) {
        if (!request(msg)) return;
        if (!strcmp(response, "WAITING")) { puts("The room has not started. Still waiting..."); continue; }
        if (!strncmp(response, "EXAM|", 5)) { exam_menu(name, response); return; }
        show_response();
        return;
    }
}
static void practice(void) {
    char count_text[16], duration[16], msg[160], input[32], choice[12];
    puts("\n=== PERSONAL PRACTICE ===\nThe timer starts as soon as the practice session is created.");
    ask("Questions (1-50, limited by the question bank): ", count_text, sizeof(count_text));
    ask("Duration in seconds (10-86400): ", duration, sizeof(duration));
    snprintf(msg, sizeof(msg), "CREATE|PRACTICE|%s|%s", count_text, duration);
    if (!request(msg) || !ok("CREATED|PRACTICE|")) return;
    int id, count; long long end_at;
    if (sscanf(response, "CREATED|PRACTICE|%d|%lld|%d", &id, &end_at, &count) != 3 || count < 1 || count > 50) {
        puts("The practice session information could not be read."); return;
    }
    printf("Practice session %d created with %d questions.\n", id, count);
    memset(questions, 0, sizeof(questions));
    int loaded = 0;
    for (int pos = 1; pos <= count; ++pos) {
        snprintf(msg, sizeof(msg), "QUESTIONS|PRACTICE|%d|%d", id, pos);
        if (!request(msg)) return;
        if (!strcmp(response, "ERR|PRACTICE_CLOSED")) break;
        if (!ok("Q|")) return;
        if (!parse_question(response, &questions[pos - 1])) {
            puts("The question could not be read."); return;
        }
        ++loaded;
    }
    if (loaded == count)
        for (int i = 0; i < count; ++i) print_question(i + 1, &questions[i]);
    puts("\nPRACTICE INSTRUCTIONS\n"
         "- Enter a question number and press Enter to select it.\n"
         "- Enter A, B, C, or D to save your answer; Enter keeps the current answer.\n"
         "- Select any question again to change its answer before submission or expiry.\n"
         "- Enter s to submit, or r to refresh the status.\n"
         "- Your result is shown after submission or automatic grading.");
    for (;;) {
        snprintf(msg, sizeof(msg), "STATUS|PRACTICE|%d", id);
        if (!request(msg)) return;
        if (!strncmp(response, "SCORE|PRACTICE|", 15)) { show_response(); return; }
        if (strncmp(response, "STATUS|PRACTICE|RUNNING|", 24)) { show_response(); return; }
        if (loaded != count) { puts("The received practice questions are incomplete."); return; }
        if (end_at <= (long long)time(NULL)) { sleep_ms(100); continue; }
        int answered = 0;
        for (int i = 0; i < count; ++i) if (questions[i].selected) ++answered;
        printf("\nPractice %d   Questions: %d   Answered: %d/%d   Time remaining: %lld seconds\n",
               id, count, answered, count, end_at - (long long)time(NULL));
        for (int i = 0; i < count; ++i)
            printf("%d. %s [%c]\n", i + 1, questions[i].text, questions[i].selected ? questions[i].selected : '-');
        if (!ask_until("Enter a question number to answer/change, s to submit, or r to refresh: ", input, sizeof(input), end_at)) {
            if (!stdin_closed) continue;
            strcpy(input, "s"); /* Submit saved answers if redirected input ends. */
            strcpy(choice, "y");
        } else if (!strcmp(input, "r")) continue;
        else if (!strcmp(input, "s")) {
            if (!ask_until("Submit now? Answers cannot be changed after submission (y/n): ", choice, sizeof(choice), end_at)) continue;
        } else {
            char *end;
            long pos = strtol(input, &end, 10);
            if (!*input || *end || pos < 1 || pos > count) {
                printf("Enter a question number from 1 to %d.\n", count); continue;
            }
            print_question((int)pos, &questions[pos - 1]);
            if (!ask_until("Answer A/B/C/D (Enter to keep current answer): ", choice, sizeof(choice), end_at)) continue;
            if (!*choice) { puts("Your current answer was kept."); continue; }
            if (strlen(choice) != 1 || !strchr("ABCDabcd", choice[0])) {
                puts("Enter one answer: A, B, C, or D."); continue;
            }
            char answer = (char)toupper((unsigned char)choice[0]);
            snprintf(msg, sizeof(msg), "ANSWER|PRACTICE|%d|%ld|%c", id, pos, answer);
            if (!request(msg)) return;
            if (!strcmp(response, "ERR|PRACTICE_CLOSED")) continue;
            if (ok("OK|ANSWER_SAVED")) {
                questions[pos - 1].selected = answer;
                printf("Answer %c saved for question %ld.\n", answer, pos);
            }
            continue;
        }
        if (!strcmp(choice, "n") || !strcmp(choice, "N")) {
            puts("Submission cancelled. You can continue answering or changing answers."); continue;
        }
        if (strcmp(choice, "y") && strcmp(choice, "Y")) { puts("Please enter y or n."); continue; }
        snprintf(msg, sizeof(msg), "SUBMIT|PRACTICE|%d", id);
        if (!request(msg)) return;
        if (!strncmp(response, "SCORE|PRACTICE|", 15)) { show_response(); return; }
        if (!strcmp(response, "ERR|PRACTICE_CLOSED")) continue; /* Deadline race: retrieve saved score. */
        show_response(); return;
    }
}
int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    setvbuf(stdin, NULL, _IONBF, 0);
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 5500;
    if (port < 1 || port > 65535 || !net_init()) { puts("Invalid port or network initialization failed."); return 1; }
    sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr; memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET; addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1 ||
        connect(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        printf("Could not connect to %s:%d. Check the server and port.\n", host, port); return 1;
    }
    if (pthread_create(&receiver_id, NULL, receiver_thread, NULL) != 0) { puts("The receiver thread could not be started."); close_socket(sock); return 1; }
    printf("Connected to server %s:%d\n", host, port);
    char choice[20];
    for (; !stdin_closed;) {
        if (!username[0]) {
            puts("\n=== ONLINE TEST SYSTEM ===\n1. Register\n2. Login\n0. Exit");
            ask("Select an option: ", choice, sizeof(choice));
            if (!strcmp(choice, "1")) register_user();
            else if (!strcmp(choice, "2")) login_user();
            else if (!strcmp(choice, "0")) break;
            else if (!stdin_closed) puts("Please select 1, 2, or 0.");
        } else {
            printf("\n=== MAIN MENU - Account: %s ===\n"
                   "1. List rooms\n2. Create room\n3. Join room\n"
                   "4. Start room (owner only)\n5. Room results\n"
                   "6. Practice\n7. Logout\n0. Exit\n", username);
            ask("Select an option: ", choice, sizeof(choice));
            if (!strcmp(choice, "1")) list_rooms();
            else if (!strcmp(choice, "2")) create_room();
            else if (!strcmp(choice, "3")) join_room();
            else if (!strcmp(choice, "4")) start_room();
            else if (!strcmp(choice, "5")) show_results();
            else if (!strcmp(choice, "6")) practice();
            else if (!strcmp(choice, "7")) {
                if (request("LOGOUT") && ok("OK|LOGOUT")) { show_response(); username[0] = 0; }
            }
            else if (!strcmp(choice, "0")) break;
            else if (!stdin_closed) puts("Please select an option from 0 to 7.");
        }
    }
    shutdown(sock, 2);
    close_socket(sock);
    pthread_join(receiver_id, NULL);
    net_cleanup(); return 0;
}
