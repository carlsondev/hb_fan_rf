#include "evlog.h"

#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

static const char *TAG = "evlog";

#define EVLOG_SUBTYPE 0x40
#define REC_SIZE 16
#define SECTOR 4096
#define REC_PER_SECTOR (SECTOR / REC_SIZE)
#define QUEUE_LEN 64

typedef struct __attribute__((packed)) {
    uint32_t seq;   // 0xFFFFFFFF = empty slot
    uint8_t boot;   // boot number, low 8 bits
    uint8_t type;
    uint8_t a;
    uint8_t chk;    // xor of the other 15 bytes ^ 0xA5
    uint32_t t_ms;  // ms since that boot
    uint32_t val;
} rec_t;
_Static_assert(sizeof(rec_t) == REC_SIZE, "record must be 16 bytes");

static const esp_partition_t *s_part;
static uint32_t s_nrec;       // capacity
static uint32_t s_next;       // slot index for the next record
static uint32_t s_seq;        // sequence number for the next record
static uint32_t s_boot;
static QueueHandle_t s_queue;
static SemaphoreHandle_t s_flash_mutex;  // writer task vs dump/clear from the console
static volatile uint32_t s_dropped;

static uint8_t chk_of(const rec_t *r)
{
    const uint8_t *p = (const uint8_t *)r;
    uint8_t c = 0xA5;
    for (int i = 0; i < REC_SIZE; i++) {
        if (i != 7) {
            c ^= p[i];
        }
    }
    return c;
}

static bool rec_valid(const rec_t *r)
{
    return r->seq != 0xFFFFFFFF && r->type > 0 && r->type < EV_MAX && r->chk == chk_of(r);
}

static void read_rec(uint32_t idx, rec_t *r)
{
    if (esp_partition_read(s_part, idx * REC_SIZE, r, REC_SIZE) != ESP_OK) {
        memset(r, 0xFF, sizeof(*r));
    }
}

// Writer side (writer task or clear, under s_flash_mutex).
static void write_rec(rec_t *r)
{
    if (s_next % REC_PER_SECTOR == 0) {
        esp_partition_erase_range(s_part, (s_next / REC_PER_SECTOR) * SECTOR, SECTOR);
    }
    r->seq = s_seq++;
    r->chk = chk_of(r);
    if (esp_partition_write(s_part, s_next * REC_SIZE, r, REC_SIZE) != ESP_OK) {
        ESP_LOGW(TAG, "write failed at slot %lu", (unsigned long)s_next);
    }
    s_next = (s_next + 1) % s_nrec;
}

static void writer_task(void *arg)
{
    (void)arg;
    rec_t r;
    for (;;) {
        if (xQueueReceive(s_queue, &r, portMAX_DELAY) == pdTRUE) {
            xSemaphoreTake(s_flash_mutex, portMAX_DELAY);
            write_rec(&r);
            xSemaphoreGive(s_flash_mutex);
        }
    }
}

static uint32_t bump_boot_count(void)
{
    nvs_handle_t h;
    uint32_t n = 0;
    if (nvs_open("hbfan", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "boots", &n);
        n++;
        nvs_set_u32(h, "boots", n);
        nvs_commit(h);
        nvs_close(h);
    }
    return n;
}

void evlog_init(void)
{
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)EVLOG_SUBTYPE, "evlog");
    if (s_part == NULL) {
        ESP_LOGE(TAG, "no evlog partition; event log disabled");
        return;
    }
    s_nrec = (s_part->size / SECTOR) * REC_PER_SECTOR;

    // Find the newest valid record; the next slot follows it.
    uint32_t best_seq = 0, best_idx = 0;
    bool any = false;
    rec_t r;
    for (uint32_t i = 0; i < s_nrec; i++) {
        read_rec(i, &r);
        if (rec_valid(&r) && (!any || r.seq > best_seq)) {
            best_seq = r.seq;
            best_idx = i;
            any = true;
        }
    }
    s_next = any ? (best_idx + 1) % s_nrec : 0;
    s_seq = any ? best_seq + 1 : 1;
    // If the next slot sits mid-sector and is not empty (an interrupted erase, or the ring just
    // wrapped), start fresh at the following sector boundary so writes always hit erased flash.
    read_rec(s_next, &r);
    if (s_next % REC_PER_SECTOR != 0 && r.seq != 0xFFFFFFFF) {
        s_next = ((s_next / REC_PER_SECTOR + 1) * REC_PER_SECTOR) % s_nrec;
    }

    s_boot = bump_boot_count();
    s_flash_mutex = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(rec_t));
    if (s_flash_mutex == NULL || s_queue == NULL ||
        xTaskCreate(writer_task, "evlog", 3072, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "could not start the event log writer");
        s_part = NULL;
        return;
    }
    ESP_LOGI(TAG, "event log: %lu records capacity, next seq %lu, boot %lu", (unsigned long)s_nrec,
             (unsigned long)s_seq, (unsigned long)s_boot);
    evlog_add(EV_BOOT, (uint8_t)esp_reset_reason(), s_boot);
}

void evlog_add(evlog_type_t type, uint8_t a, uint32_t val)
{
    if (s_part == NULL || s_queue == NULL) {
        return;
    }
    rec_t r = {
        .seq = 0,
        .boot = (uint8_t)s_boot,
        .type = (uint8_t)type,
        .a = a,
        .chk = 0,
        .t_ms = (uint32_t)(esp_timer_get_time() / 1000),
        .val = val,
    };
    if (xQueueSend(s_queue, &r, 0) != pdTRUE) {
        s_dropped++;
    }
}

uint32_t evlog_boot(void) { return s_part ? s_boot : 0; }

static const char *speed_str(uint8_t s)
{
    static const char *n[] = {"off", "low", "medium", "high"};
    return s < 4 ? n[s] : "?";
}

static void print_rec(const rec_t *r)
{
    printf("#%lu b%u %lu.%03lus ", (unsigned long)r->seq, r->boot, (unsigned long)(r->t_ms / 1000),
           (unsigned long)(r->t_ms % 1000));
    switch (r->type) {
    case EV_BOOT: printf("BOOT #%lu reset_reason=%u\n", (unsigned long)r->val, r->a); break;
    case EV_RESTORE: printf("RESTORE %s last_on=%s from=%s\n", speed_str(r->a), speed_str(r->val & 0xFF),
                            (r->val >> 8) == 1 ? "nvs-state" : "fanmode"); break;
    case EV_HEARTBEAT: printf("HEARTBEAT thread=%s radio=%s fabrics=%u free_heap=%luKB rf_loop_age=%lus\n",
                              (r->a & 1) ? "attached" : "DETACHED", (r->a & 2) ? "ok" : "DOWN", r->a >> 4,
                              (unsigned long)(r->val >> 16), (unsigned long)(r->val & 0xFFFF)); break;
    case EV_THREAD: printf("THREAD %s\n", r->a ? "attached" : "DETACHED"); break;
    case EV_COMMISSION: {
        static const char *n[] = {"?", "complete", "failsafe-expired", "window-opened", "window-closed",
                                  "fabric-removed", "fabric-committed"};
        printf("COMMISSION %s\n", r->a < 7 ? n[r->a] : "?");
        break;
    }
    case EV_ATTR_WRITE: printf("WRITE %s=%lu\n", r->a == 0 ? "FanMode" : r->a == 2 ? "PercentSetting" :
                               r->a == 5 ? "SpeedSetting" : "attr", (unsigned long)r->val); break;
    case EV_DRIVE: printf("DRIVE mode=%lu percent=%lu -> target=%s\n", (unsigned long)(r->val & 0xFF),
                          (unsigned long)((r->val >> 8) & 0xFF), speed_str(r->a)); break;
    case EV_RESUME: printf("RESUME last speed %s\n", speed_str(r->a)); break;
    case EV_SETTLED: printf("SETTLED %s\n", speed_str(r->a)); break;
    case EV_REPORT: printf("HOME_SHOWS %s (no request)\n", speed_str(r->a)); break;
    case EV_KICK: printf("KICK high, then %s\n", speed_str(r->a)); break;
    case EV_SEND: printf("SEND %s attempt=%lu result=%s\n", speed_str(r->a), (unsigned long)(r->val >> 24),
                         esp_err_to_name((esp_err_t)(r->val & 0xFFFFFF))); break;
    case EV_ALREADY: printf("ALREADY %s, nothing sent\n", speed_str(r->a)); break;
    case EV_GIVE_UP: printf("GIVE_UP on %s, Home reverts to %s\n", speed_str(r->a), speed_str((uint8_t)r->val)); break;
    case EV_REMOTE: printf("REMOTE %s (%lu frames)\n", speed_str(r->a), (unsigned long)r->val); break;
    case EV_REMOTE_IGNORED: printf("REMOTE_IGNORED %s (%lu frames)\n", r->a == 1 ? "fragment" : "other DIP",
                                   (unsigned long)r->val); break;
    case EV_REMOTE_OVERRIDE: printf("REMOTE_OVERRIDES pending app request\n"); break;
    case EV_RADIO_RECOVER: printf("RADIO_RECOVER %s (%s)\n", r->a ? "ok" : "FAILED",
                                  esp_err_to_name((esp_err_t)r->val)); break;
    case EV_RADIO_CHECK_FAIL: printf("RADIO_CHECK_FAIL chip reset or misconfigured\n"); break;
    case EV_RX_OVERFLOW: printf("RX_OVERFLOW total dropped=%lu\n", (unsigned long)r->val); break;
    case EV_NVS_ERROR: printf("NVS_ERROR %s\n", esp_err_to_name((esp_err_t)r->val)); break;
    case EV_LOG_CLEARED: printf("LOG_CLEARED\n"); break;
    default: printf("type=%u a=%u val=%lu\n", r->type, r->a, (unsigned long)r->val); break;
    }
}

void evlog_dump(int max)
{
    if (s_part == NULL) {
        printf("event log unavailable\n");
        return;
    }
    // Hold the mutex only for the snapshot: printing thousands of records takes tens of seconds,
    // and the writer must keep emptying its queue meanwhile. Flash reads are serialized by the
    // driver; a record the writer erases or replaces during the dump fails validation (or is a
    // newer one) and is skipped.
    xSemaphoreTake(s_flash_mutex, portMAX_DELAY);
    uint32_t end = s_next;  // one past the newest record
    xSemaphoreGive(s_flash_mutex);

    // Walk backwards from the newest to find where to start, then print forwards. Erased slots
    // are skipped, not treated as the end: after an interrupted write, evlog_init() continues at
    // the next sector, leaving erased slots between the new records and the older history.
    uint32_t count = 0, start = end;
    rec_t r;
    for (uint32_t k = 1; k <= s_nrec; k++) {
        uint32_t idx = (end + s_nrec - k) % s_nrec;
        read_rec(idx, &r);
        if (!rec_valid(&r)) {
            continue;
        }
        start = idx;
        count++;
        if (max > 0 && count >= (uint32_t)max) {
            break;
        }
    }
    printf("event log: boot %lu now, uptime %llus, showing %lu record(s), %lu dropped this boot\n",
           (unsigned long)s_boot, (unsigned long long)(esp_timer_get_time() / 1000000), (unsigned long)count,
           (unsigned long)s_dropped);
    uint32_t shown = 0;
    for (uint32_t idx = start; shown < count; idx = (idx + 1) % s_nrec) {
        read_rec(idx, &r);
        if (rec_valid(&r)) {
            print_rec(&r);
            shown++;
            if (shown % 32 == 0) {
                vTaskDelay(1);  // let the console drain on long dumps
            }
        }
        if ((idx + 1) % s_nrec == end) {
            break;
        }
    }
}

void evlog_clear(void)
{
    if (s_part == NULL) {
        return;
    }
    xSemaphoreTake(s_flash_mutex, portMAX_DELAY);
    esp_partition_erase_range(s_part, 0, s_part->size);
    s_next = 0;
    xSemaphoreGive(s_flash_mutex);
    evlog_add(EV_LOG_CLEARED, 0, 0);
}
