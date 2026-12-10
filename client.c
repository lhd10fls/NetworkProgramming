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
                printf("\n[Hết giờ] Phòng %s đã tự chấm. Bạn trả lời đúng %d/%d câu.\n", room, score, total);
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
        fprintf(stderr, "Mất kết nối tới server.\n"); return 0;
    }
    pthread_mutex_lock(&response_mutex);
    while (!response_ready && connection_alive) pthread_cond_wait(&response_cond, &response_mutex);
    int ok = response_ready;
    awaiting_response = 0;
    pthread_mutex_unlock(&response_mutex);
    if (!ok) fprintf(stderr, "Mất kết nối tới server.\n");
    return ok;
}
static const char *state_label(const char *state) {
    if (!strcmp(state, "WAITING")) return "Chưa bắt đầu";
    if (!strcmp(state, "RUNNING")) return "Đang diễn ra";
    if (!strcmp(state, "FINISHED")) return "Đã kết thúc";
    return "Không xác định";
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
        {"BAD_REQUEST", "Yêu cầu không hợp lệ. Kiểm tra tên, số câu và thời lượng."},
        {"TOO_MANY_FIELDS", "Yêu cầu có quá nhiều trường dữ liệu."},
        {"UNKNOWN_COMMAND", "Thao tác không được hỗ trợ."},
        {"LOGIN_REQUIRED", "Bạn cần đăng nhập trước khi thực hiện thao tác này."},
        {"CREDENTIALS", "Tên tài khoản hoặc mật khẩu không đúng."},
        {"ALREADY_LOGGED_IN", "Tài khoản đang được sử dụng trên kết nối khác."},
        {"FORBIDDEN", "Bạn không có quyền thực hiện thao tác này."},
        {"NOT_PARTICIPANT", "Bạn chưa tham gia phòng thi này hoặc phòng không tồn tại."},
        {"ROOM_NOT_FOUND", "Không tìm thấy phòng thi."},
        {"PRACTICE_NOT_FOUND", "Không tìm thấy bài luyện tập thuộc tài khoản của bạn."},
        {"USER_EXISTS", "Tên tài khoản đã được sử dụng."},
        {"ROOM_EXISTS", "Tên phòng đã được sử dụng. Hãy chọn tên khác."},
        {"ROOM_NOT_WAITING", "Phòng đã bắt đầu hoặc kết thúc; không thể tham gia hay bắt đầu lại."},
        {"ROOM_FULL", "Phòng đã đủ 32 thành viên."},
        {"NO_PARTICIPANTS", "Chưa có người tham gia. Hãy chờ ít nhất một thành viên vào phòng."},
        {"NOT_RUNNING", "Phòng hiện không ở trạng thái đang thi."},
        {"EXAM_CLOSED", "Bài chưa bắt đầu, đã nộp, hết giờ hoặc vị trí câu không hợp lệ."},
        {"PRACTICE_CLOSED", "Bài/câu luyện tập không còn mở hoặc không thuộc tài khoản của bạn."},
        {"RESULT_NOT_READY", "Kết quả cá nhân chưa sẵn sàng."},
        {"ROOM_NOT_FINISHED", "Phòng chưa kết thúc. Chưa thể xem bảng điểm chung."},
        {"NOT_ENOUGH_QUESTIONS", "Ngân hàng không đủ số câu đã yêu cầu. Hãy chọn ít câu hơn."},
        {"DB", "Không thể xử lý dữ liệu. Hãy kiểm tra server."},
        {"PASSWORD_HASH", "Không thể xử lý mật khẩu. Hãy thử lại sau."}
    };
    if (!strncmp(response, "ERR|", 4)) {
        for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i)
            if (!strcmp(response + 4, errors[i].reason)) {
                printf("Thông báo: %s\n", errors[i].text); return;
            }
        puts("Server không thể hoàn thành yêu cầu."); return;
    }
    int correct, total;
    const char *score = NULL;
    int practice_score = !strncmp(response, "SCORE|PRACTICE|", 15);
    if (practice_score) score = response + 15;
    else if (!strncmp(response, "SCORE|", 6)) score = response + 6;
    else if (!strncmp(response, "FINISHED|", 9)) score = response + 9;
    if (score && sscanf(score, "%d|%d", &correct, &total) == 2) {
        printf("\n=== KẾT QUẢ %s ===\nBạn trả lời đúng %d/%d câu.\nBài đã được chấm và lưu kết quả.\n",
               practice_score ? "LUYỆN TẬP" : "BÀI THI", correct, total);
        return;
    }
    if (!strcmp(response, "OK|REGISTERED")) puts("Đăng ký thành công. Hãy đăng nhập để sử dụng.");
    else if (!strcmp(response, "OK|LOGOUT")) puts("Đã đăng xuất tài khoản.");
    else if (!strcmp(response, "OK|ANSWER_SAVED")) puts("Đã lưu đáp án.");
    else if (!strcmp(response, "WAITING")) puts("Phòng chưa bắt đầu. Đang chờ chủ phòng...");
    else if (!strncmp(response, "STATUS|PRACTICE|RUNNING|", 24)) {
        long long end_at = 0; sscanf(response + 24, "%lld", &end_at);
        long long left = end_at - (long long)time(NULL);
        printf("Bài luyện tập đang diễn ra. Thời gian còn lại: %lld giây.\n", left > 0 ? left : 0);
    } else if (!strncmp(response, "STATUS|", 7)) {
        char state[24]; long long end_at;
        if (sscanf(response + 7, "%23[^|]|%lld", state, &end_at) == 2)
            printf("Trạng thái phòng: %s.\n", state_label(state));
        else puts("Không đọc được trạng thái phòng.");
    } else puts("Không đọc được kết quả từ server.");
}
static int ok(const char *prefix) {
    if (strncmp(response, prefix, strlen(prefix))) {
        show_response(); return 0;
    }
    return 1;
}
static int clean(const char *s, size_t max) {
    if (!valid_field(s, max)) {
        printf("Dữ liệu phải có từ 1 đến %zu byte UTF-8, không chứa dấu | hoặc ký tự điều khiển.\n", max);
        return 0;
    }
    return 1;
}
static void register_user(void) {
    char user[64], pass[160], msg[320];
    puts("\n=== ĐĂNG KÝ TÀI KHOẢN ===");
    ask("Tên tài khoản: ", user, sizeof(user));
    ask("Mật khẩu: ", pass, sizeof(pass));
    if (!clean(user, 32) || !clean(pass, 128)) return;
    snprintf(msg, sizeof(msg), "REGISTER|%s|%s", user, pass);
    if (request(msg)) show_response();
}
static void login_user(void) {
    char user[64], pass[160], msg[320];
    puts("\n=== ĐĂNG NHẬP ===");
    ask("Tên tài khoản: ", user, sizeof(user)); ask("Mật khẩu: ", pass, sizeof(pass));
    if (!clean(user, 32) || !clean(pass, 128)) return;
    snprintf(msg, sizeof(msg), "LOGIN|%s|%s", user, pass);
    if (request(msg) && ok("OK|LOGIN")) {
        snprintf(username, sizeof(username), "%s", user);
        printf("Đăng nhập thành công. Xin chào %s!\n", username);
    }
}
static void list_rooms(void) {
    if (!request("LIST|ROOMS") || !ok("ROOMS")) return;
    struct { char name[64], state[24], owner[64]; int count, duration; } rows[100];
    int size = 0;
    size_t name_width = text_width("Tên phòng"), owner_width = text_width("Người tạo");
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
    puts("\n=== DANH SÁCH PHÒNG THI ===");
    if (!size) { puts("Chưa có phòng thi nào."); return; }
    cell("Tên phòng", name_width); cell("Trạng thái", 14);
    cell("Số câu", 7); cell("Thời gian (s)", 13); cell("Người tạo", owner_width); putchar('\n');
    for (int i = 0; i < size; ++i) {
        char count[16], duration[16];
        snprintf(count, sizeof(count), "%d", rows[i].count);
        snprintf(duration, sizeof(duration), "%d", rows[i].duration);
        cell(rows[i].name, name_width); cell(state_label(rows[i].state), 14);
        cell(count, 7); cell(duration, 13); cell(rows[i].owner, owner_width); putchar('\n');
    }
    puts("Dùng tên phòng ở cột đầu để tham gia, bắt đầu hoặc xem kết quả.");
}
static void create_room(void) {
    char name[64], count[16], duration[16], msg[160];
    puts("\n=== TẠO PHÒNG THI ===");
    ask("Tên phòng: ", name, sizeof(name));
    ask("Số câu (1-50, không vượt ngân hàng câu hỏi): ", count, sizeof(count));
    ask("Thời lượng tính bằng giây (10-86400): ", duration, sizeof(duration));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "CREATE|ROOM|%s|%s|%s", name, count, duration);
    if (request(msg) && ok("OK|ROOM|WAITING"))
        printf("Tạo phòng thành công!\nTên phòng: %s\nSố câu: %s   Thời lượng: %s giây\n"
               "Trạng thái: Chưa bắt đầu. Chờ thành viên tham gia rồi chọn Bắt đầu phòng thi.\n",
               name, count, duration);
}
static void start_room(void) {
    char name[64], msg[100]; puts("\n=== BẮT ĐẦU PHÒNG THI ===");
    ask("Tên phòng bạn đã tạo: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "START|ROOM|%s", name);
    if (request(msg) && ok("OK|STARTED"))
        printf("Phòng %s đã bắt đầu. Server đã tính giờ và cung cấp đề cho thành viên đang chờ.\n", name);
}
static void show_results(void) {
    char name[64], msg[100]; puts("\n=== XEM KẾT QUẢ PHÒNG THI ===");
    ask("Tên phòng: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "RESULTS|ROOM|%s", name);
    if (!request(msg) || !ok("RESULTS")) return;
    struct { char user[64]; int correct, total, automatic; } rows[32];
    int size = 0;
    size_t width = text_width("Tài khoản");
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
    printf("\nBẢNG ĐIỂM: %s\n", name);
    if (!size) { puts("Chưa có bản ghi kết quả."); return; }
    cell("Tài khoản", width); cell("Đúng/Tổng", 10); puts("Hình thức nộp");
    for (int i = 0; i < size; ++i) {
        char score[32]; snprintf(score, sizeof(score), "%d/%d", rows[i].correct, rows[i].total);
        cell(rows[i].user, width); cell(score, 10);
        puts(rows[i].automatic ? "Tự chấm khi hết giờ" : "Nộp sớm");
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
    if (q->selected) printf("Đáp án đã lưu: %c\n", q->selected);
    else puts("Đáp án đã lưu: Chưa trả lời");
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
        puts("Không đọc được thông tin đề thi."); return;
    }
    memset(questions, 0, sizeof(questions));
    int loaded = 0;
    for (char *line = first ? first + 1 : NULL; line && *line; ) {
        char *next = strchr(line, '\n');
        if (next) *next = 0;
        if (loaded < count && parse_question(line, &questions[loaded])) ++loaded;
        line = next ? next + 1 : NULL;
    }
    if (loaded != count) { puts("Đề thi nhận được chưa đủ câu hỏi."); return; }
    printf("\n=== ĐỀ THI: %s ===\n", name);
    for (int i = 0; i < count; ++i) print_question(i + 1, &questions[i]);
    puts("\nHƯỚNG DẪN LÀM BÀI\n"
         "- Nhập số thứ tự câu hỏi rồi nhấn Enter để chọn câu.\n"
         "- Nhập A, B, C hoặc D rồi nhấn Enter để lưu đáp án.\n"
         "- Chọn lại câu để đổi đáp án khi còn giờ và chưa nộp.\n"
         "- Nhập s để nộp bài; nhập r để cập nhật trạng thái.\n"
         "- Hết giờ, server tự chấm các đáp án đã lưu.");
    char input[32], choice[12], msg[160];
    for (; !stdin_closed;) {
        snprintf(msg, sizeof(msg), "STATUS|ROOM|%s", name);
        if (!request(msg)) return;
        if (!strncmp(response, "SCORE|", 6)) { show_response(); return; }
        if (strncmp(response, "STATUS|RUNNING|", 15)) { show_response(); return; }
        long long remaining = end_at - (long long)time(NULL);
        if (remaining < 0) remaining = 0;
        printf("\nPhòng: %s   Số câu: %d   Thời gian còn lại: %lld giây\n", name, count, remaining);
        for (int i = 0; i < count; ++i)
            printf("%d. %s [%c]\n", i + 1, questions[i].text, questions[i].selected ? questions[i].selected : '-');
        if (!ask_until("Nhập số câu để làm/đổi đáp án, s để nộp, r để cập nhật: ", input, sizeof(input), end_at)) {
            snprintf(msg, sizeof(msg), "STATUS|ROOM|%s", name);
            puts("\nĐã hết thời gian làm bài.");
            if (request(msg)) show_response();
            return;
        }
        if (!strcmp(input, "r")) continue;
        if (!strcmp(input, "s")) {
            if (!ask_until("Nộp bài ngay? Sau khi nộp không thể đổi đáp án (y/n): ", choice, sizeof(choice), end_at)) continue;
            if (strcmp(choice, "y")) continue;
            snprintf(msg, sizeof(msg), "SUBMIT|ROOM|%s", name);
            if (!request(msg)) return;
            if (!strncmp(response, "SCORE|", 6)) { show_response(); return; }
            show_response(); continue;
        }
        char *end; long x = strtol(input, &end, 10);
        if (!*input || *end || x < 1 || x > count) { printf("Hãy nhập số câu từ 1 đến %d.\n", count); continue; }
        print_question((int)x, &questions[x - 1]);
        if (!ask_until("Đáp án A/B/C/D: ", choice, sizeof(choice), end_at)) continue;
        if (strlen(choice) != 1 || !strchr("ABCDabcd", choice[0])) { puts("Hãy nhập một đáp án A, B, C hoặc D."); continue; }
        char answer = (char)toupper((unsigned char)choice[0]);
        snprintf(msg, sizeof(msg), "ANSWER|ROOM|%s|%ld|%c", name, x, answer);
        if (!request(msg)) return;
        if (ok("OK|ANSWER_SAVED")) {
            questions[x - 1].selected = answer;
            printf("Đã lưu đáp án %c cho câu %ld.\n", answer, x);
        }
    }
}
static void join_room(void) {
    char name[64], msg[100]; puts("\n=== THAM GIA PHÒNG THI ===");
    ask("Tên phòng: ", name, sizeof(name));
    if (!clean(name, 48)) return;
    snprintf(msg, sizeof(msg), "JOIN|ROOM|%s", name);
    if (!request(msg) || !ok("OK|JOINED")) return;
    printf("Đã tham gia phòng %s. Đang chờ chủ phòng bắt đầu...\n", name);
    snprintf(msg, sizeof(msg), "AWAIT|ROOM|%s", name);
    for (;;) {
        if (!request(msg)) return;
        if (!strcmp(response, "WAITING")) { puts("Phòng chưa bắt đầu. Tiếp tục chờ..."); continue; }
        if (!strncmp(response, "EXAM|", 5)) { exam_menu(name, response); return; }
        show_response();
        return;
    }
}
static void practice(void) {
    char count_text[16], duration[16], msg[160], input[32], choice[12];
    puts("\n=== LUYỆN TẬP CÁ NHÂN ===\nBài bắt đầu tính giờ ngay khi tạo thành công.");
    ask("Số câu (1-50, không vượt ngân hàng câu hỏi): ", count_text, sizeof(count_text));
    ask("Thời lượng tính bằng giây (10-86400): ", duration, sizeof(duration));
    snprintf(msg, sizeof(msg), "CREATE|PRACTICE|%s|%s", count_text, duration);
    if (!request(msg) || !ok("CREATED|PRACTICE|")) return;
    int id, count; long long end_at;
    if (sscanf(response, "CREATED|PRACTICE|%d|%lld|%d", &id, &end_at, &count) != 3 || count < 1 || count > 50) {
        puts("Không đọc được thông tin bài luyện tập."); return;
    }
    printf("Đã tạo bài luyện tập số %d, gồm %d câu.\n", id, count);
    puts("Nhập A/B/C/D rồi Enter để trả lời; Enter trống để bỏ qua.\nCác câu được hiển thị lần lượt.");
    for (int pos = 1; pos <= count; ++pos) {
        snprintf(msg, sizeof(msg), "QUESTIONS|PRACTICE|%d|%d", id, pos);
        if (!request(msg) || !ok("Q|")) break;
        Question q; if (!parse_question(response, &q)) { puts("Không đọc được câu hỏi."); break; }
        print_question(pos, &q);
        long long remaining = end_at - (long long)time(NULL);
        printf("Câu %d/%d   Thời gian còn lại: %lld giây\n", pos, count, remaining > 0 ? remaining : 0);
        if (!ask_until("Đáp án A/B/C/D (Enter để bỏ qua): ", input, sizeof(input), end_at)) break;
        if (strlen(input) == 1 && strchr("ABCDabcd", input[0])) {
            snprintf(msg, sizeof(msg), "ANSWER|PRACTICE|%d|%d|%c", id, pos, toupper((unsigned char)input[0]));
            if (!request(msg)) return;
            if (!ok("OK|ANSWER_SAVED")) break;
            printf("Đã lưu đáp án %c cho câu %d.\n", toupper((unsigned char)input[0]), pos);
        } else if (*input) {
            puts("Lựa chọn không hợp lệ; câu này chưa được lưu đáp án.");
        } else {
            puts("Đã bỏ qua câu này.");
        }
    }
    if (!ask_until("Nộp luyện tập: y để nộp; phím khác chỉ xem trạng thái rồi về menu: ", choice, sizeof(choice), end_at)) strcpy(choice, "y");
    snprintf(msg, sizeof(msg), "%s|PRACTICE|%d", !strcmp(choice, "y") ? "SUBMIT" : "STATUS", id);
    if (request(msg)) show_response();
}
int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    setvbuf(stdin, NULL, _IONBF, 0);
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 5500;
    if (port < 1 || port > 65535 || !net_init()) { puts("Cổng không hợp lệ hoặc không khởi tạo được mạng."); return 1; }
    sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr; memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET; addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1 ||
        connect(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        printf("Không kết nối được tới %s:%d. Hãy kiểm tra server và cổng.\n", host, port); return 1;
    }
    if (pthread_create(&receiver_id, NULL, receiver_thread, NULL) != 0) { puts("Không khởi tạo được luồng nhận dữ liệu."); close_socket(sock); return 1; }
    printf("Đã kết nối tới server %s:%d\n", host, port);
    char choice[20];
    for (; !stdin_closed;) {
        if (!username[0]) {
            puts("\n=== HỆ THỐNG THI TRẮC NGHIỆM ===\n1. Đăng ký\n2. Đăng nhập\n0. Thoát");
            ask("Chọn chức năng: ", choice, sizeof(choice));
            if (!strcmp(choice, "1")) register_user();
            else if (!strcmp(choice, "2")) login_user();
            else if (!strcmp(choice, "0")) break;
            else if (!stdin_closed) puts("Hãy chọn 1, 2 hoặc 0.");
        } else {
            printf("\n=== MENU CHÍNH - Tài khoản: %s ===\n"
                   "1. Xem danh sách phòng thi\n2. Tạo phòng thi\n3. Tham gia phòng thi\n"
                   "4. Bắt đầu phòng thi (chủ phòng)\n5. Xem kết quả phòng thi\n"
                   "6. Luyện tập cá nhân\n7. Đăng xuất\n0. Thoát\n", username);
            ask("Chọn chức năng: ", choice, sizeof(choice));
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
            else if (!stdin_closed) puts("Hãy chọn một chức năng từ 0 đến 7.");
        }
    }
    shutdown(sock, 2);
    close_socket(sock);
    pthread_join(receiver_id, NULL);
    net_cleanup(); return 0;
}
