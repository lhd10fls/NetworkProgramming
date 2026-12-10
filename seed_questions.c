#include "seed_questions.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *text, *a, *b, *c, *d, *correct, *topic, *difficulty;
} SeedQuestion;

static const SeedQuestion starter_questions[] = {
    {"2 + 3 bằng bao nhiêu?", "4", "5", "6", "7", "B", "toan_hoc", "easy"},
    {"10 - 4 bằng bao nhiêu?", "4", "5", "6", "7", "C", "toan_hoc", "easy"},
    {"3 nhân 2 bằng bao nhiêu?", "6", "5", "7", "8", "A", "toan_hoc", "easy"},
    {"Hình tam giác có mấy cạnh?", "2", "4", "5", "3", "D", "toan_hoc", "easy"},
    {"Một giờ có bao nhiêu phút?", "30", "45", "60", "90", "C", "toan_hoc", "easy"},
    {"Một tuần có mấy ngày?", "5", "7", "6", "8", "B", "doi_song", "easy"},
    {"Một năm có mấy tháng?", "12", "10", "11", "13", "A", "doi_song", "easy"},
    {"Con vật nào kêu meo meo?", "Chó", "Gà", "Vịt", "Mèo", "D", "con_vat", "easy"},
    {"Con vật nào thường cho sữa?", "Gà", "Vịt", "Bò", "Cá", "C", "con_vat", "easy"},
    {"Con vật nào sống dưới nước?", "Cá", "Chó", "Mèo", "Gà", "A", "con_vat", "easy"},
    {"Con vật nào có vòi dài?", "Hổ", "Voi", "Thỏ", "Mèo", "B", "con_vat", "easy"},
    {"Bộ phận nào của cây hút nước?", "Lá", "Hoa", "Quả", "Rễ", "D", "cay_coi", "easy"},
    {"Cây nào cho hạt gạo?", "Cây lúa", "Cây cam", "Cây xoài", "Cây dừa", "A", "cay_coi", "easy"},
    {"Quả nào thường vàng khi chín?", "Dưa hấu", "Chuối", "Cà tím", "Thanh long", "B", "cay_coi", "easy"},
    {"Cây xanh cần gì để quang hợp?", "Muối", "Dầu ăn", "Ánh sáng", "Nhựa", "C", "cay_coi", "easy"},
    {"Đèn giao thông màu đỏ yêu cầu gì?", "Dừng lại", "Đi tiếp", "Tăng tốc", "Vượt xe", "A", "doi_song", "easy"},
    {"Khi sang đường, nên đi ở đâu?", "Giữa đường", "Chỗ khuất", "Lòng đường", "Vạch qua đường", "D", "doi_song", "easy"},
    {"Trước khi ăn, ta nên làm gì?", "Đi ngủ", "Rửa tay", "Chơi game", "Chạy bộ", "B", "doi_song", "easy"},
    {"Dùng vật nào để xem giờ?", "Cái bát", "Cái thìa", "Đồng hồ", "Quyển vở", "C", "doi_song", "easy"},
    {"Sữa chua thường được làm từ gì?", "Gạo", "Ngô", "Khoai", "Sữa", "D", "doi_song", "easy"},
    {"5 + 5 bằng bao nhiêu?", "8", "9", "10", "11", "C", "toan_hoc", "easy"},
    {"12 chia 3 bằng bao nhiêu?", "4", "3", "5", "6", "A", "toan_hoc", "easy"},
    {"8 - 3 bằng bao nhiêu?", "3", "4", "6", "5", "D", "toan_hoc", "easy"},
    {"4 nhân 4 bằng bao nhiêu?", "12", "16", "18", "20", "B", "toan_hoc", "easy"},
    {"Một mét bằng bao nhiêu xăng-ti-mét?", "10", "50", "100", "1000", "C", "toan_hoc", "easy"},
    {"Một ngày có bao nhiêu giờ?", "24", "12", "30", "60", "A", "doi_song", "easy"},
    {"Hình vuông có mấy cạnh?", "3", "5", "6", "4", "D", "toan_hoc", "easy"},
    {"0 + 7 bằng bao nhiêu?", "0", "7", "1", "14", "B", "toan_hoc", "easy"},
    {"Con vật nào kêu gâu gâu?", "Chó", "Mèo", "Gà", "Vịt", "A", "con_vat", "easy"},
    {"Con vật nào thường gáy vào buổi sáng?", "Bò", "Cá", "Mèo", "Gà trống", "D", "con_vat", "easy"},
    {"Cá dùng bộ phận nào để bơi?", "Cánh", "Vây", "Chân", "Tai", "B", "con_vat", "easy"},
    {"Con vật nào có mai cứng trên lưng?", "Thỏ", "Chó", "Rùa", "Gà", "C", "con_vat", "easy"},
    {"Con vật nào có cổ rất dài?", "Hươu cao cổ", "Lợn", "Mèo", "Thỏ", "A", "con_vat", "easy"},
    {"Con vật nào tạo ra mật ong?", "Kiến", "Bướm", "Muỗi", "Ong", "D", "con_vat", "easy"},
    {"Con vật nào có tám chân?", "Kiến", "Nhện", "Gà", "Mèo", "B", "con_vat", "easy"},
    {"Con vật nào thường có túi để mang con?", "Ngựa", "Bò", "Kangaroo", "Chó", "C", "con_vat", "easy"},
    {"Bộ phận nào thường mọc từ cành và có màu xanh?", "Lá", "Rễ", "Hạt", "Vỏ thân", "A", "cay_coi", "easy"},
    {"Cây nào thường cho quả cam?", "Cây lúa", "Cây tre", "Cây chuối", "Cây cam", "D", "cay_coi", "easy"},
    {"Hạt cây cần được làm gì để bắt đầu trồng?", "Đốt cháy", "Gieo xuống đất", "Ngâm dầu", "Sơn màu", "B", "cay_coi", "easy"},
    {"Quả dừa mọc trên cây nào?", "Cây xoài", "Cây chuối", "Cây dừa", "Cây cam", "C", "cay_coi", "easy"},
    {"Bộ phận nào giúp cây đứng vững và mang cành lá?", "Thân cây", "Cánh hoa", "Hạt", "Quả", "A", "cay_coi", "easy"},
    {"Loài hoa nào thường có gai trên thân?", "Hoa sen", "Hoa cúc", "Hoa hướng dương", "Hoa hồng", "D", "cay_coi", "easy"},
    {"Ta dùng đồ vật nào để che mưa khi đi bộ?", "Cái bát", "Cái ô", "Cái thìa", "Cái ghế", "B", "doi_song", "easy"},
    {"Nên bỏ rác vào đâu?", "Lòng đường", "Sông", "Thùng rác", "Sân trường", "C", "doi_song", "easy"},
    {"Đồ vật nào dùng để chải răng?", "Bàn chải đánh răng", "Lược", "Thước", "Bút", "A", "doi_song", "easy"},
    {"Khi đi xe máy, cần đội gì để bảo vệ đầu?", "Khăn tay", "Kính bơi", "Găng tay", "Mũ bảo hiểm", "D", "doi_song", "easy"},
    {"Đồ vật nào thường dùng để cắt giấy?", "Thìa", "Kéo", "Cốc", "Lược", "B", "doi_song", "easy"},
    {"Ta dùng giác quan nào để nghe âm thanh?", "Mắt", "Mũi", "Tai", "Lưỡi", "C", "doi_song", "easy"},
    {"Khi trời tối, ta thường bật gì để chiếu sáng?", "Đèn", "Quạt", "Vòi nước", "Bếp ga", "A", "doi_song", "easy"},
    {"Một ki-lô-gam bằng bao nhiêu gam?", "10", "100", "500", "1000", "D", "toan_hoc", "easy"}
};

int seed_questions(sqlite3 *db) {
    const char *skip = getenv("EXAM_SKIP_SEED");
    if (skip && strcmp(skip, "1") == 0) return 1;

    /* Upgrade only the exact original 20-question sample bank. Custom banks
     * are left alone; existing question IDs and exam references never change. */
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) return 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM questions", -1, &stmt, NULL) != SQLITE_OK) goto rollback;
    int result = sqlite3_step(stmt);
    int count = result == SQLITE_ROW ? sqlite3_column_int(stmt, 0) : -1;
    sqlite3_finalize(stmt);
    stmt = NULL;
    if (count < 0) goto rollback;
    size_t first = 0;
    if (count > 0) {
        if (count != 20) goto unchanged;
        const char *match = "SELECT COUNT(*) FROM questions WHERE text=? AND a=? AND b=? AND c=? AND d=? AND correct=? AND topic=? AND difficulty=?";
        if (sqlite3_prepare_v2(db, match, -1, &stmt, NULL) != SQLITE_OK) goto rollback;
        int original = 1;
        for (size_t i = 0; i < 20; ++i) {
            const SeedQuestion *q = &starter_questions[i];
            const char *values[] = {q->text, q->a, q->b, q->c, q->d, q->correct, q->topic, q->difficulty};
            for (int j = 0; j < 8; ++j)
                if (sqlite3_bind_text(stmt, j + 1, values[j], -1, SQLITE_STATIC) != SQLITE_OK) goto rollback;
            if (sqlite3_step(stmt) != SQLITE_ROW) goto rollback;
            if (sqlite3_column_int(stmt, 0) != 1) { original = 0; break; }
            sqlite3_reset(stmt); sqlite3_clear_bindings(stmt);
        }
        sqlite3_finalize(stmt); stmt = NULL;
        if (!original) goto unchanged;
        first = 20;
    }

    const char *sql = "INSERT INTO questions(text,a,b,c,d,correct,topic,difficulty) VALUES(?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto rollback;
    }
    int ok = 1;
    for (size_t i = first; i < sizeof(starter_questions) / sizeof(starter_questions[0]); ++i) {
        const SeedQuestion *q = &starter_questions[i];
        const char *values[] = {q->text, q->a, q->b, q->c, q->d, q->correct, q->topic, q->difficulty};
        for (int j = 0; j < 8; ++j)
            if (sqlite3_bind_text(stmt, j + 1, values[j], -1, SQLITE_STATIC) != SQLITE_OK) ok = 0;
        if (!ok || sqlite3_step(stmt) != SQLITE_DONE) { ok = 0; break; }
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
    }
    sqlite3_finalize(stmt);
    stmt = NULL;
    if (ok && sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) return 1;
rollback:
    if (stmt) sqlite3_finalize(stmt);
    sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    return 0;
unchanged:
    if (sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) return 1;
    goto rollback;
}
