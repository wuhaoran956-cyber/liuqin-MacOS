// SPDX-License-Identifier: MIT
// Persistent UFS diagnostic log writer for Xiaomi Pad 6 Pro (liuqin, SM8475).
// Enabled with boot-arg log=1: every second writes structured GPU/Metal/Display/HW
// slots and the streaming XNU kernel message buffer (msgbufp) to the bounded
// 32 MiB log window at the end of hfs (NativeUfs native_ufs_log_*), using
// the exact SHLOG001 v5 binary format decoded by scripts/read-liuqin-log.py.
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <kern/misc_protos.h>
#include <IOKit/IOLib.h>
#include <string.h>
#include <stdint.h>
#include "ShengAudioAbi.h"

/* ArmCpu strong hooks required for static arm64e kernel linking (zero DYLD_CHAINED_IMPORT). */
void (*arm64_platform_sleep_hook)(int boot_cpu) = 0;
__attribute__((weak, visibility("hidden"))) void *sheng_pmu_fixup = 0;
__attribute__((weak, visibility("hidden"))) int unixnu_armcpu_spi_mask_refuse(unsigned int irq, int refuse)
{
    (void)irq;
    (void)refuse;
    return -536870201; /* kIOReturnUnsupported: UFS stays in polling mode */
}

/* NativeUfs bounded log window exports (strongly defined in NativeUfs.cpp). */
extern int native_ufs_log_open(uint64_t *, uint64_t *, const char **);
extern int native_ufs_log_write(uint64_t, uint32_t, const void *);
extern int native_ufs_log_sync(void);
extern int native_ufs_log_panic(void);
extern unsigned native_ufs_store_gpt_check(void);

/* XNU kernel message buffer (bsd/sys/msgbuf.h leading fields). */
struct boot_log_msgbuf {
    int msg_magic, msg_size, msg_bufx, msg_bufr;
    char *msg_bufc;
};
extern struct boot_log_msgbuf *msgbufp;

/* Optional board/GPU/display telemetry (build-sheng-source-storage.py generates
 * hidden weak zero defaults in BootLogDefaults.c for every weak_import below). */
struct boot_log_metal_diag {uint32_t opens, busy, bad, closes, reports, property_reads, foreign_opens, foreign_type, name_reads, calls, last_selector, last_status, ext_entries, ext_selector, ext_status, ext_in, ext_out, tunnel_calls, probes, sel_bits[8], mb_maps, mb_calls, marks_total, marks[16], chk_macf, chk_res, chk_type, type_pass_lo, type_pass_hi, attach_status, inflight, inflight_since_calls, forced_unmaps; char opener[3][17]; char reader[3][17]; char name_reader[17]; char starter[3][17]; char report[64]; char report2[64];};
extern struct boot_log_metal_diag native_adreno_metal_diag __attribute__((weak_import));
extern volatile uint32_t native_liuqin_gpu_stats[8] __attribute__((weak_import));
extern volatile uint32_t native_gpu_dcvs[15] __attribute__((weak_import));
extern unsigned int memorystatus_available_pages;
extern unsigned int vm_page_free_count;
extern int nprocs;
extern volatile uint64_t native_ufs_block_reads, native_ufs_block_failures;
extern volatile uint32_t native_adreno_method_stats[20][4];
extern volatile uint32_t native_adreno_bo_memory[8], native_adreno_bo_sizes[6][2];
extern volatile uint32_t native_adreno_import_memory[4], native_adreno_window_overflow[4][3];
extern volatile uint32_t native_adreno_bo_owners[24][4], native_adreno_import_owners[24][4], native_adreno_view_owners[24][4];
extern volatile uint64_t native_adreno_import_diag[10], native_adreno_import_live[35];
extern volatile uint32_t native_adreno_stall_hang, native_adreno_switch_timeouts;
extern volatile uint32_t native_adreno_fence_wait[8];
extern volatile uint64_t armcpu_psci_idle_stats[9] __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_reason __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_size[2] __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_options[3] __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_state[3] __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_rects[2][4] __attribute__((weak_import));
extern volatile uint64_t native_legacy_rej_surface[7] __attribute__((weak_import));
extern char native_legacy_rej_class[32] __attribute__((weak_import));

extern uint32_t ml_outside_memory_pages, ml_outside_memory_refused;
extern volatile uint64_t native_gop_gpu_offers,native_gop_gpu_completions,native_gop_gpu_failures,native_gop_gpu_abandoned;
extern void native_ufs_stats_text(char *, size_t);
extern bool native_adreno_fences_detail(uint32_t *, uint32_t *, uint32_t *);
extern char native_liuqin_gpu_phase[64] __attribute__((weak_import));
extern char native_liuqin_gpu_log[2048] __attribute__((weak_import));
extern uint32_t native_adreno_publish_stats(uint32_t *) __attribute__((weak_import));
extern volatile uint32_t native_adreno_mount_fail[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_cp_aperture[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_table_switches[8] __attribute__((weak_import));
extern volatile uint32_t native_legacy_stage __attribute__((weak_import));
extern volatile uint32_t native_legacy_swap_accepted_count __attribute__((weak_import));
extern volatile uint32_t native_legacy_swap_rejected_count __attribute__((weak_import));
extern volatile uint32_t native_legacy_rej_reason __attribute__((weak_import));
extern volatile uint32_t native_legacy_gpu_fallbacks __attribute__((weak_import));
extern volatile uint32_t native_legacy_gpu_last_status __attribute__((weak_import));
extern volatile uint32_t native_legacy_formats[10] __attribute__((weak_import));
extern volatile uint32_t native_legacy_direct[14] __attribute__((weak_import));
extern volatile uint64_t native_legacy_copy_n __attribute__((weak_import));
extern volatile uint64_t native_legacy_copy_last __attribute__((weak_import));
extern volatile uint64_t native_legacy_copy_max __attribute__((weak_import));
extern volatile uint32_t native_ufs_dpu_state __attribute__((weak_import));
extern volatile uint32_t native_ufs_dpu_check[8] __attribute__((weak_import));
extern volatile uint32_t native_ufs_dpu_smmu[24] __attribute__((weak_import));
extern volatile uint32_t native_dpu_stats[20] __attribute__((weak_import));
extern volatile uint32_t native_dpu_pipes[54] __attribute__((weak_import));
extern volatile uint32_t armcpu_smp_running __attribute__((weak_import));
extern volatile uint64_t armcpu_ipi_sent __attribute__((weak_import));
extern volatile uint64_t armcpu_ipi_interrupts __attribute__((weak_import));
extern volatile uint32_t armcpu_gic_boot[8] __attribute__((weak_import));
extern volatile uint32_t armcpu_core_sgi[8] __attribute__((weak_import));
extern volatile uint32_t armcpu_core_timer[8] __attribute__((weak_import));
extern char native_cpufreq_row[120] __attribute__((weak_import));
extern volatile uint32_t native_touch_stage_done __attribute__((weak_import));
extern volatile uint32_t native_touch_frames __attribute__((weak_import));
extern volatile uint32_t native_touch_diag[8] __attribute__((weak_import));
extern volatile uint32_t native_touch_wd[6] __attribute__((weak_import));
extern volatile uint32_t native_touch_wake_diag[6] __attribute__((weak_import));
extern volatile uint32_t native_touch_irq_stats[4] __attribute__((weak_import));
extern volatile uint32_t native_touch_hid_reports __attribute__((weak_import));
extern volatile uint32_t native_pen_seq __attribute__((weak_import));
extern volatile uint32_t native_pen_frames __attribute__((weak_import));
extern volatile uint32_t native_pen_hid_reports __attribute__((weak_import));
extern volatile int32_t native_pen_state __attribute__((weak_import));
extern volatile int32_t native_pen_x __attribute__((weak_import));
extern volatile int32_t native_pen_y __attribute__((weak_import));
extern volatile int32_t native_pen_pressure __attribute__((weak_import));
extern volatile int32_t native_pen_tilt_x __attribute__((weak_import));
extern volatile int32_t native_pen_tilt_y __attribute__((weak_import));
extern volatile int32_t native_pen_distance __attribute__((weak_import));
extern volatile int32_t native_pen_battery __attribute__((weak_import));
extern volatile int32_t native_pen_init __attribute__((weak_import));
extern volatile int32_t native_pen_ack __attribute__((weak_import));
extern volatile uint32_t native_pen_hid_started __attribute__((weak_import));
extern void boot_reset_watchdog_ping(void) __attribute__((weak_import));
extern void sheng_wifi_awdl_sleep_quiesce(void) __attribute__((weak_import));
struct boot_log_armcpu_sleep_stats {uint32_t phase, entries, spurious, last_intid, last_reason, cpu_off_failures; uint64_t asleep_ticks; uint32_t masked, ticks, unarmed;};
extern volatile int32_t sheng_sleep_stats[8] __attribute__((weak_import));
extern volatile uint32_t native_keyboard_lid_closed __attribute__((weak_import));
extern volatile uint32_t sheng_system_sleeping __attribute__((weak_import));
extern volatile struct boot_log_armcpu_sleep_stats armcpu_sleep_stats __attribute__((weak_import));
extern int native_owner_space_text(char *, size_t) __attribute__((weak_import));
extern int native_ufs_log_mark(uint64_t, const void *) __attribute__((weak_import));
extern int boot_reset_wdt_probe(uint64_t *) __attribute__((weak_import));
extern uint32_t cs_text_fixup_parsed __attribute__((weak_import));
extern uint32_t cs_text_fixup_applied __attribute__((weak_import));
extern volatile uint32_t native_dpu_stats[20] __attribute__((weak_import));
extern volatile uint32_t native_dpu_more[40] __attribute__((weak_import));
extern volatile int32_t native_keyboard_ctl[2] __attribute__((weak_import));
extern volatile uint32_t native_cpufreq_gov[9] __attribute__((weak_import));
extern volatile int32_t native_thermal_now[8] __attribute__((weak_import));
extern volatile int32_t native_thermal_peak[8] __attribute__((weak_import));
extern volatile int32_t native_buttons_stats[10] __attribute__((weak_import));
extern volatile int32_t native_backlight_stats[16] __attribute__((weak_import));
extern volatile int32_t native_keyboard_stats[16] __attribute__((weak_import));
extern volatile int32_t native_keyboard_hid_stats[6] __attribute__((weak_import));
extern volatile uint32_t native_usb_stats[54] __attribute__((weak_import));
extern volatile int32_t native_adsp_stats[16] __attribute__((weak_import));
extern volatile int32_t native_battery_stats[16] __attribute__((weak_import));
extern volatile int32_t native_battery_raw[10] __attribute__((weak_import));
extern volatile uint32_t native_board_clock[16] __attribute__((weak_import));
extern volatile int32_t native_audio_stats[16] __attribute__((weak_import));
extern volatile int32_t native_audio_tdm[5] __attribute__((weak_import));
extern volatile int32_t native_audio_trim[17] __attribute__((weak_import));
extern volatile uint32_t native_audio_amps[4][4] __attribute__((weak_import));
extern volatile int32_t native_audio_service[8] __attribute__((weak_import));
extern volatile int32_t native_mic_stats[16] __attribute__((weak_import));
extern volatile int32_t native_mic_capture[8] __attribute__((weak_import));
extern volatile uint32_t native_mic_regs[16] __attribute__((weak_import));
extern volatile int32_t native_audio_sync[5] __attribute__((weak_import));
extern volatile int32_t native_audio_passed __attribute__((weak_import));
extern volatile uint64_t native_audio_pa __attribute__((weak_import));
extern volatile uint64_t native_audio_clock[4] __attribute__((weak_import));
extern const ShengAudioDiag *sheng_audio_diag(void) __attribute__((weak_import));
extern char native_iokit_busy_text[4][192] __attribute__((weak_import));
extern volatile int32_t native_wifi_stats[16] __attribute__((weak_import));
extern volatile int32_t native_wcn_pwr[8] __attribute__((weak_import));
extern volatile int32_t native_wifi_rf[8] __attribute__((weak_import));
extern volatile uint32_t sheng_wifi_sleep_stats[6] __attribute__((weak_import));
extern volatile uint32_t native_wifi_boot[8] __attribute__((weak_import));
extern volatile uint32_t sheng_wifi_sleep_ps_stats[4] __attribute__((weak_import));
extern volatile uint32_t native_cpufreq_sleep[6] __attribute__((weak_import));
extern volatile uint32_t native_gpu_sleep[4] __attribute__((weak_import));
extern char native_liuqin_wifi_log[2048] __attribute__((weak_import));
extern volatile uint64_t native_bluetooth_stats[32] __attribute__((weak_import));
extern volatile uint32_t native_bluetooth_boot_state[12] __attribute__((weak_import));
extern volatile uint32_t native_bluetooth_processes[4] __attribute__((weak_import));
extern volatile uint64_t native_bluetooth_ibs[8] __attribute__((weak_import));
extern volatile uint32_t native_bluetooth_discovery[18] __attribute__((weak_import));
extern size_t sheng_bluetooth_hci_dump(char *, size_t, uint64_t *) __attribute__((weak_import));

/* SHLOG001 v5 on-disk layout (matches UniXNU-sheng/scripts/read-sheng-log.py). */
enum {
    LogBlock = 4096,
    LogMsgFirst = 1,
    LogMsgBlocks = 32,
    LogSlotFirst = 33,
    LogSlotBlocks = 16,
    LogPeriodMs = 1000,
    LogMaxErrors = 3,
};

struct boot_log_header {
    char magic[8];                 /* "SHLOG001" */
    uint32_t version, header_bytes;
    uint64_t boot_id;              /* CNTPCT when the writer started */
    uint64_t first_lba;            /* absolute 4096-byte LBA on LUN 0 */
    uint32_t window_blocks, msg_first, msg_blocks, msg_bytes;
    uint32_t slot_first, slot_blocks, slot_count, slots_written;
    uint32_t uptime_s, rounds, write_errors, gpt_open, gpt_last, state;
    char tag[32];
    uint32_t export_first, export_blocks, export_bytes, export_generation;
    uint32_t export_below;
    uint32_t diag_first, diag_bytes;
    uint32_t msg_mode, msg_resyncs, msg_head_lo, msg_head_hi;
};
_Static_assert(__builtin_offsetof(struct boot_log_header, msg_head_hi) == 160, "SHLOG001 v5 msg_head_hi offset mismatch");
_Static_assert(sizeof(struct boot_log_header) == 168, "SHLOG001 v5 header size mismatch");

/* Writer state observed by SourceStorage.cpp boot_log_check:
 * 0 off, 1 waiting, 2 writing, 3 stopped after errors, 4 stopped (GPT changed), 5 panic flushed. */
volatile unsigned int boot_log_state, boot_log_rounds, boot_log_errors;
const char *volatile boot_log_open_refusal = "";
volatile uint64_t boot_log_first_lba;

static int boot_log_started;
static volatile int boot_log_panicked;
static uint8_t *boot_log_buffer;
static uint8_t *boot_log_panic_buffer;
#if XNU_TARGET_OS_OSX
extern void (*liuqin_panic_sink)(const char *, size_t);
static void liuqin_panic_log(const char *, size_t);
#endif
static uint8_t *boot_log_msg_ring;
static struct boot_log_header *volatile boot_log_live;

static struct {
    const char *bufc;
    int size, bufx, synced;
    uint64_t head, written;
} msg_stream;

static uint64_t log_ticks(void)
{
    uint64_t t = 0;
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(t));
    return t;
}

static size_t put_line(char *out, size_t at, size_t cap, const char *line)
{
    if (!line || !*line || at + 2 >= cap) return at;
    size_t len = strlen(line);
    if (at + len + 2 > cap) len = cap - at - 2;
    memcpy(out + at, line, len);
    at += len;
    out[at++] = '\n';
    out[at] = '\0';
    return at;
}

static uint32_t copy_msgbuf(uint8_t *out)
{
    memset(out, 0, LogMsgBlocks * LogBlock);
    struct boot_log_msgbuf *m = msgbufp;
    if (!m || !m->msg_bufc || m->msg_size <= 0) return 0;
    int size = m->msg_size, x = m->msg_bufx;
    if (x < 0 || x >= size) x = 0;
    uint32_t n = 0;
    int i = size > (int)(LogMsgBlocks * LogBlock) ? size - (int)(LogMsgBlocks * LogBlock) : 0;
    for (; i < size && n < LogMsgBlocks * LogBlock; ++i) {
        char c = m->msg_bufc[(x + i) % size];
        if (c) out[n++] = (uint8_t)c;
    }
    return n;
}

static void msg_append(uint8_t c)
{
    if (!c) return;
    const uint64_t cap = (uint64_t)LogMsgBlocks * LogBlock;
    boot_log_msg_ring[msg_stream.head % cap] = c;
    ++msg_stream.head;
}

static void msg_stream_round(uint32_t *resyncs)
{
    struct boot_log_msgbuf *m = msgbufp;
    if (!m || !m->msg_bufc || m->msg_size <= 0) return;
    const int size = m->msg_size;
    int x = m->msg_bufx;
    if (x < 0 || x >= size) x = 0;
    if (!msg_stream.synced || msg_stream.bufc != m->msg_bufc || msg_stream.size != size) {
        if (msg_stream.synced) ++*resyncs;
        const int window = (int)(LogMsgBlocks * LogBlock);
        for (int i = size > window ? size - window : 0; i < size; ++i)
            msg_append((uint8_t)m->msg_bufc[(x + i) % size]);
        msg_stream.bufc = m->msg_bufc;
        msg_stream.size = size;
        msg_stream.synced = 1;
    } else {
        for (int i = msg_stream.bufx; i != x; i = (i + 1 == size) ? 0 : i + 1)
            msg_append((uint8_t)m->msg_bufc[i]);
    }
    msg_stream.bufx = x;
}

static int msg_stream_write(void)
{
    if (msg_stream.written == msg_stream.head) return 1;
    uint64_t first = msg_stream.written / LogBlock;
    uint64_t end = (msg_stream.head + LogBlock - 1) / LogBlock;
    if (end - first > LogMsgBlocks) first = end - LogMsgBlocks;
    int ok = 1;
    while (ok && first < end) {
        const uint32_t at = (uint32_t)(first % LogMsgBlocks);
        uint32_t n = (uint32_t)(end - first);
        if (n > LogMsgBlocks - at) n = LogMsgBlocks - at;
        ok = native_ufs_log_write(LogMsgFirst + at, n, boot_log_msg_ring + (uint64_t)at * LogBlock);
        first += n;
    }
    if (ok) msg_stream.written = msg_stream.head;
    return ok;
}

#if XNU_TARGET_OS_OSX
extern void liuqin_zone_report(char *, size_t, unsigned);
extern volatile uint32_t native_data_persist_state, native_data_persist_header, native_data_write_back;
extern volatile uint64_t native_data_persist_first_lba, native_data_persist_present, native_data_persist_writes;
extern volatile uint64_t native_data_persist_syncs, native_data_persist_errors, native_ram_block_resident_bytes;
#endif
static size_t compose_slot(char *out, size_t cap, uint32_t slot, unsigned now, const char *tag, uint64_t freq)
{
    size_t at = 0;
    char row[320];
    clock_sec_t sec = 0;
    clock_usec_t us = 0;
    clock_get_calendar_microtime(&sec, &us);
    snprintf(row, sizeof row, "liuqin slot=%u t=%us rounds=%u errors=%u tag=%s",
             slot, now, boot_log_rounds, boot_log_errors, tag ? tag : "");
    at = put_line(out, at, cap, row);

    snprintf(row, sizeof row, "[clock] epoch=%llu.%06u ticks=%llu hz=%llu boot=%llu",
             (unsigned long long)sec, (unsigned)us, (unsigned long long)log_ticks(),
             (unsigned long long)freq, (unsigned long long)boot_log_live->boot_id);
    at = put_line(out, at, cap, row);
    snprintf(row, sizeof row, "[memory] outside_pages=%u refused=%u page_bytes=%u",
             ml_outside_memory_pages, ml_outside_memory_refused, (unsigned)PAGE_SIZE);
    at = put_line(out, at, cap, row);
#if XNU_TARGET_OS_OSX
    static char zone_report[512];
    snprintf(row, sizeof row, "[data] state=%u header=%u lba=%llu wb=%u resident_KiB=%llu present=%llu writes=%llu syncs=%llu errors=%llu",
             native_data_persist_state, native_data_persist_header, native_data_persist_first_lba,
             native_data_write_back, native_ram_block_resident_bytes >> 10, native_data_persist_present,
             native_data_persist_writes, native_data_persist_syncs, native_data_persist_errors);
    at = put_line(out, at, cap, row);
    zone_report[0] = 0;
    liuqin_zone_report(zone_report, sizeof zone_report, slot);
    at = put_line(out, at, cap, zone_report);
#endif
    static char ufs[768]; /* Only the regular log writer composes slots. */
    native_ufs_stats_text(ufs, sizeof ufs);
    at = put_line(out, at, cap, ufs);
    if (&native_gpu_dcvs) {
        snprintf(row, sizeof row, "[perf] available_pages=%u free_pages=%u procs=%d gpu_level=%u changes=%u errors=%u busy10s=%u touch_boosts=%u wakes=%u",
                 memorystatus_available_pages, vm_page_free_count, nprocs, native_gpu_dcvs[1],
                 native_gpu_dcvs[2], native_gpu_dcvs[3], native_gpu_dcvs[4], native_gpu_dcvs[13], native_gpu_dcvs[14]);
        at = put_line(out, at, cap, row);
    }
    if (&native_cpufreq_gov && &native_thermal_now) {
        const volatile uint32_t *gv = native_cpufreq_gov;
        const volatile int32_t *tn = native_thermal_now;
        const volatile int32_t *tp = native_thermal_peak;
        snprintf(row, sizeof row,
                 "[pwr] mhz=%u/%u/%u busy=%u/%u/%u%% T=%d/%d/%d/%dC peak=%d/%d/%d/%dC gpu=%u%% lvl=%u",
                 gv[1], gv[4], gv[7], gv[2] / 10, gv[5] / 10, gv[8] / 10,
                 tn[0] > 0 ? tn[0] / 1000 : -1, tn[1] > 0 ? tn[1] / 1000 : -1,
                 tn[2] > 0 ? tn[2] / 1000 : -1, tn[4] > 0 ? tn[4] / 1000 : -1,
                 tp[0] > 0 ? tp[0] / 1000 : -1, tp[1] > 0 ? tp[1] / 1000 : -1,
                 tp[2] > 0 ? tp[2] / 1000 : -1, tp[4] > 0 ? tp[4] / 1000 : -1,
                 &native_gpu_dcvs ? native_gpu_dcvs[4] : 0u,
                 &native_gpu_dcvs ? native_gpu_dcvs[1] : 0u);
        at = put_line(out, at, cap, row);
    }
    if (&sheng_sleep_stats && &armcpu_sleep_stats) {
        const volatile int32_t *ss = sheng_sleep_stats;
        const volatile struct boot_log_armcpu_sleep_stats *cs = &armcpu_sleep_stats;
        uint64_t wdt_since = 0;
        const int wdt_st = &boot_reset_wdt_probe ? boot_reset_wdt_probe(&wdt_since) : -999;
        snprintf(row, sizeof row,
                 "[sleep] st=%d sleeps=%d lidwake=%d pwrwake=%d lidclosed=%d reg=%d will=%d hason=%d entering=%u cpu_phase=%u entries=%u spur=%u intid=%u reason=%u off_fail=%u asleep_ms=%llu masked=%u ticks=%u unarm=%u wdt_st=%d wdt_ms=%llu lid=%u",
                 ss[0], ss[1], ss[2], ss[3], ss[4], ss[5], ss[6], ss[7],
                 &sheng_system_sleeping ? (unsigned)sheng_system_sleeping : 0u,
                 cs->phase, cs->entries, cs->spurious, cs->last_intid, cs->last_reason, cs->cpu_off_failures,
                 (unsigned long long)(freq ? cs->asleep_ticks * 1000ull / freq : 0ull),
                 cs->masked, cs->ticks, cs->unarmed, wdt_st, (unsigned long long)wdt_since,
                 &native_keyboard_lid_closed ? native_keyboard_lid_closed : 0u);
        at = put_line(out, at, cap, row);
    }
    if (&armcpu_psci_idle_stats) {
        const volatile uint64_t *p = armcpu_psci_idle_stats;
        snprintf(row, sizeof row,
                 "[psci] att=%llu pd=%llu inl=%llu err=%llu mig=%llu skt=%llu sks=%llu dbgskip=%llu gicr=%llu",
                 (unsigned long long)p[0], (unsigned long long)p[1], (unsigned long long)p[2], (unsigned long long)p[3],
                 (unsigned long long)p[4], (unsigned long long)p[5], (unsigned long long)p[6], (unsigned long long)p[7],
                 (unsigned long long)p[8]);
        at = put_line(out, at, cap, row);
    }
    if (&native_keyboard_ctl) {
        snprintf(row, sizeof row, "[kb ctl] backlight=%d ok=0x%x", native_keyboard_ctl[0], (uint32_t)native_keyboard_ctl[1]);
        at = put_line(out, at, cap, row);
    }
    if (&native_dpu_stats && native_dpu_stats[0] >= 2) {
        const uint32_t f0 = native_dpu_stats[5], f1 = native_dpu_stats[6], us = native_dpu_stats[18], per = native_dpu_stats[19];
        const uint32_t counted_mhz = us ? (uint32_t)((uint64_t)(uint32_t)(f1 - f0) * 1000000000ull / us / 1000ull) : 0;
        const uint32_t timed_mhz = per ? 1000000000u / per / 1000u : 0;
        snprintf(row, sizeof row, "[dpu rate] frames=%u->%u us=%u counted_mhz=%u period_us=%u timed_mhz=%u hsync=%#x",
                 f0, f1, us, counted_mhz, per, timed_mhz,
                 &native_dpu_more ? native_dpu_more[37] : 0u);
        at = put_line(out, at, cap, row);
    }
    if (&cs_text_fixup_parsed && cs_text_fixup_parsed) {
        snprintf(row, sizeof row, "[text fixup] parsed=%u applied=%u", cs_text_fixup_parsed, cs_text_fixup_applied);
        at = put_line(out, at, cap, row);
    }
    if (&native_owner_space_text) {
        char space[224];
        space[0] = 0;
        if (native_owner_space_text(space, sizeof space) >= 0 && space[0]) {
            snprintf(row, sizeof row, "[space] %s", space);
            at = put_line(out, at, cap, row);
        }
    }
    if (&native_liuqin_gpu_stats && native_liuqin_gpu_stats[0] == 9) {
        uint32_t issued = 0, retired = 0, detail[3] = {0};
        const bool valid = native_adreno_fences_detail(&issued, &retired, detail);
        static uint32_t lastIssued, lastRetired, missed;
        if (valid) {lastIssued=issued;lastRetired=retired;missed=0;}
        else ++missed;
        if (&armcpu_core_timer) {
            const volatile uint32_t *t=armcpu_core_timer;
            snprintf(row,sizeof row,"[heartbeat] timers=%u,%u,%u,%u,%u,%u,%u,%u last_valid_gpu=%u/%u missed=%u",
                     t[0],t[1],t[2],t[3],t[4],t[5],t[6],t[7],lastIssued,lastRetired,missed);
            at=put_line(out,at,cap,row);
        }
        // Sample existing counters without taking the GPU lock or walking tasks.
        const volatile uint32_t *bo = native_adreno_bo_memory, *im = native_adreno_import_memory;
        const volatile uint64_t *di = native_adreno_import_diag, *live = native_adreno_import_live;
        snprintf(row, sizeof row, "[bo] MiB=%u peak=%u alloc_fail=%u/0x%x import_count=%u import_KiB=%u peak_KiB=%u import_fail=%llu/0x%x stage=%u bytes=%llu free_refused=%llu/0x%x overflow=%u/%u/%u/%u",
                 bo[4], bo[5], bo[2], bo[3], im[0], im[1], im[2], (unsigned long long)di[1],
                 (unsigned)di[2], (unsigned)di[3], (unsigned long long)di[4],
                 (unsigned long long)live[1], (unsigned)live[2], native_adreno_window_overflow[0][0],
                 native_adreno_window_overflow[1][0], native_adreno_window_overflow[2][0], native_adreno_window_overflow[3][0]);
        at = put_line(out, at, cap, row);
        const volatile uint32_t (*sizes)[2] = native_adreno_bo_sizes;
        snprintf(row, sizeof row, "[bo-size] count/KiB <=64K:%u/%u <=1M:%u/%u <=4M:%u/%u <=16M:%u/%u <=64M:%u/%u larger:%u/%u",
                 sizes[0][0], sizes[0][1], sizes[1][0], sizes[1][1], sizes[2][0], sizes[2][1],
                 sizes[3][0], sizes[3][1], sizes[4][0], sizes[4][1], sizes[5][0], sizes[5][1]);
        at = put_line(out, at, cap, row);
        const unsigned methods[] = {2,3,4,13,14,16};
        for (unsigned j=0; j<sizeof methods/sizeof methods[0]; ++j) {
            const volatile uint32_t *m = native_adreno_method_stats[methods[j]];
            snprintf(row, sizeof row, "[bo-op] method=%u calls=%u errors=%u last=0x%x total_us=%u",
                     methods[j], m[0], m[1], m[2], m[3]);
            at = put_line(out, at, cap, row);
        }
        const volatile uint32_t (*owners[])[4] = {native_adreno_bo_owners, native_adreno_import_owners, native_adreno_view_owners};
        const char *kinds[] = {"alloc","import","view"};
        for (unsigned kind=0; kind<3; ++kind) {
            for (unsigned j=0; j<24; ++j) {
                const volatile uint32_t *v = owners[kind][j];
                const unsigned pid=v[0], kib=v[1], count=v[2], peak=v[3];
                if (!pid || !count || pid!=v[0]) continue;
                snprintf(row, sizeof row, "[bo-owner] %s pid=%u count=%u KiB=%u peak=%u",
                         kinds[kind], pid, count, kib, peak);
                at = put_line(out, at, cap, row);
            }
        }
        const volatile uint32_t *submit = native_adreno_method_stats[5];
        const volatile uint32_t *wait = native_adreno_method_stats[6];
        snprintf(row, sizeof row, "[progress] fence_valid=%u state=%u issued=%u retired=%u hangs=%u switch_timeouts=%u submit=%u/%u/0x%x wait=%u/%u/0x%x ufs_reads=%llu failures=%llu",
                 (unsigned)valid, detail[2], issued, retired, native_adreno_stall_hang,
                 native_adreno_switch_timeouts, submit[0], submit[1], submit[2], wait[0], wait[1], wait[2],
                 (unsigned long long)native_ufs_block_reads, (unsigned long long)native_ufs_block_failures);
        at = put_line(out, at, cap, row);
        snprintf(row, sizeof row, "[scanout] offered=%llu completed=%llu failed=%llu abandoned=%llu",
                 (unsigned long long)native_gop_gpu_offers,(unsigned long long)native_gop_gpu_completions,
                 (unsigned long long)native_gop_gpu_failures,(unsigned long long)native_gop_gpu_abandoned);
        at = put_line(out, at, cap, row);
        const volatile uint32_t *fw = native_adreno_fence_wait;
        snprintf(row, sizeof row, "[fence] waits=%u timeouts=%u target=%u observed=%u submitted=%u completed=%u no_job=%u bad_arg=%u",
                 fw[0], fw[1], fw[2], fw[3], fw[4], fw[5], fw[6], fw[7]);
        at = put_line(out, at, cap, row);
    }
    if (&native_liuqin_gpu_stats && &native_liuqin_gpu_phase) {
        snprintf(row, sizeof row, "[gpu] st=%u rc=%u mhz=%u gmu=0x%x/0x%x mtl=%u/0x%x/%u phase=%.60s",
                 native_liuqin_gpu_stats[0], native_liuqin_gpu_stats[1], native_liuqin_gpu_stats[4],
                 native_liuqin_gpu_stats[2], native_liuqin_gpu_stats[3],
                 native_liuqin_gpu_stats[5], native_liuqin_gpu_stats[6], native_liuqin_gpu_stats[7],
                 native_liuqin_gpu_phase);
        at = put_line(out, at, cap, row);
    }

    if (&native_adreno_publish_stats && &native_adreno_cp_aperture && &native_adreno_table_switches && &native_adreno_mount_fail) {
        uint32_t closed = 0;
        const uint32_t opened = native_adreno_publish_stats(&closed);
        snprintf(row, sizeof row,
                 "[metal] pub=%u/%u ap=0x%x/0x%x/0x%x/m%u sw=cp:%u/cpu:%u/cr:%u/ds:%u/live:%u/pk:%u/e:0x%x/s:%u mnt=%u/0x%x/q:%u/n:%u",
                 opened, closed,
                 native_adreno_cp_aperture[0], native_adreno_cp_aperture[1],
                 native_adreno_cp_aperture[2], native_adreno_cp_aperture[3],
                 native_adreno_table_switches[0], native_adreno_table_switches[1],
                 native_adreno_table_switches[2], native_adreno_table_switches[3],
                 native_adreno_table_switches[4], native_adreno_table_switches[5],
                 native_adreno_table_switches[6], native_adreno_table_switches[7],
                 native_adreno_mount_fail[0], native_adreno_mount_fail[1],
                 native_adreno_mount_fail[2], native_adreno_mount_fail[3]);
        at = put_line(out, at, cap, row);
    }

    if (&native_adreno_metal_diag) {
        const struct boot_log_metal_diag *d = &native_adreno_metal_diag;
        snprintf(row, sizeof row,
                 "[metal diag] opens=%u busy=%u bad=%u closes=%u rpt=%u prop=%u name=%u calls=%u sel=%u st=0x%x mb=%u/%u marks=%u infl=%u",
                 d->opens, d->busy, d->bad, d->closes, d->reports, d->property_reads, d->name_reads,
                 d->calls, d->last_selector, d->last_status, d->mb_maps, d->mb_calls, d->marks_total, d->inflight);
        at = put_line(out, at, cap, row);
        snprintf(row, sizeof row,
                 "[metal who] open=%.16s,%.16s start=%.16s,%.16s rpt=%.63s | rpt2=%.63s",
                 d->opener[0], d->opener[1], d->starter[0], d->starter[1], d->report, d->report2);
        at = put_line(out, at, cap, row);
    }

    if (&native_legacy_stage) {
        const uint64_t copy_last_us = (&native_legacy_copy_last && freq) ? (native_legacy_copy_last * 1000000ULL / freq) : 0;
        const uint64_t copy_max_us = (&native_legacy_copy_max && freq) ? (native_legacy_copy_max * 1000000ULL / freq) : 0;
        snprintf(row, sizeof row,
                 "[display] st=%u ok=%u rej=%u/%u gpu_fb=%u/0x%x copy=%llu last=%lluus max=%lluus fmt=%u/%u/%u/no=%u:%08x dir=%u gpu=%u/%u cpu=%u/%u",
                 native_legacy_stage,
                 &native_legacy_swap_accepted_count ? native_legacy_swap_accepted_count : 0u,
                 &native_legacy_swap_rejected_count ? native_legacy_swap_rejected_count : 0u,
                 &native_legacy_rej_reason ? native_legacy_rej_reason : 0u,
                 &native_legacy_gpu_fallbacks ? native_legacy_gpu_fallbacks : 0u,
                 &native_legacy_gpu_last_status ? native_legacy_gpu_last_status : 0u,
                 (unsigned long long)(&native_legacy_copy_n ? native_legacy_copy_n : 0ULL),
                 (unsigned long long)copy_last_us, (unsigned long long)copy_max_us,
                 &native_legacy_formats ? native_legacy_formats[0] : 0u,
                 &native_legacy_formats ? native_legacy_formats[1] : 0u,
                 &native_legacy_formats ? native_legacy_formats[2] : 0u,
                 &native_legacy_formats ? native_legacy_formats[3] : 0u,
                 &native_legacy_formats ? native_legacy_formats[4] : 0u,
                 &native_legacy_formats ? native_legacy_formats[5] : 0u,
                 &native_legacy_formats ? native_legacy_formats[6] : 0u,
                 &native_legacy_formats ? native_legacy_formats[7] : 0u,
                 &native_legacy_formats ? native_legacy_formats[8] : 0u,
                 &native_legacy_formats ? native_legacy_formats[9] : 0u);
        at = put_line(out, at, cap, row);
    }
    if (&native_legacy_rej_reason && &native_legacy_rej_size) {
        snprintf(row, sizeof row,
                 "[swaprej] reason=%u dims=%ux%u rect0=%u,%u,%u,%u rect1=%u,%u,%u,%u opts=%u/%u/%u state=%x/%x/%x surf=%llux%llu fmt=%u/%u stride=%llu alloc=%llu bytes=%llu class=%.24s",
                 native_legacy_rej_reason, native_legacy_rej_size[0], native_legacy_rej_size[1],
                 native_legacy_rej_rects[0][0], native_legacy_rej_rects[0][1], native_legacy_rej_rects[0][2], native_legacy_rej_rects[0][3],
                 native_legacy_rej_rects[1][0], native_legacy_rej_rects[1][1], native_legacy_rej_rects[1][2], native_legacy_rej_rects[1][3],
                 native_legacy_rej_options[0], native_legacy_rej_options[1], native_legacy_rej_options[2],
                 native_legacy_rej_state[0], native_legacy_rej_state[1], native_legacy_rej_state[2],
                 (unsigned long long)native_legacy_rej_surface[0], (unsigned long long)native_legacy_rej_surface[1],
                 (unsigned)native_legacy_rej_surface[2], (unsigned)native_legacy_rej_surface[3],
                 (unsigned long long)native_legacy_rej_surface[4], (unsigned long long)native_legacy_rej_surface[5],
                 (unsigned long long)native_legacy_rej_surface[6], native_legacy_rej_class);
        at = put_line(out, at, cap, row);
    }

    if (&native_ufs_dpu_state && &native_legacy_direct) {
        snprintf(row, sizeof row,
                 "[dpu] smmu=0x%x chk=0x%x/0x%x/0x%x/0x%x flips=%u map=%u fail=%u slow=%u max=%uus fb=%u boot=%u wait=%u/%u/%u",
                 native_ufs_dpu_state,
                 &native_ufs_dpu_check ? native_ufs_dpu_check[0] : 0u,
                 &native_ufs_dpu_check ? native_ufs_dpu_check[1] : 0u,
                 &native_ufs_dpu_check ? native_ufs_dpu_check[2] : 0u,
                 &native_ufs_dpu_check ? native_ufs_dpu_check[3] : 0u,
                 native_legacy_direct[0], native_legacy_direct[1], native_legacy_direct[2],
                 native_legacy_direct[3], native_legacy_direct[4], native_legacy_direct[7],
                 native_legacy_direct[8], native_legacy_direct[9], native_legacy_direct[12],
                 native_legacy_direct[13]);
        at = put_line(out, at, cap, row);
    }

    snprintf(row, sizeof row,
             "[hw] smp=%u touch=%u/%u btn=%d/%d/%d/%d bl=%d/%d/req=%d/applied=%d/err=%d cpu=%.64s",
             &armcpu_smp_running ? armcpu_smp_running : 0u,
             &native_touch_stage_done ? native_touch_stage_done : 0u,
             &native_touch_frames ? native_touch_frames : 0u,
             &native_buttons_stats ? native_buttons_stats[0] : 0,
             &native_buttons_stats ? native_buttons_stats[4] : 0,
             &native_buttons_stats ? native_buttons_stats[5] : 0,
             &native_buttons_stats ? native_buttons_stats[8] : 0,
             &native_backlight_stats ? native_backlight_stats[0] : 0,
             &native_backlight_stats ? native_backlight_stats[3] : 0,
             &native_backlight_stats ? native_backlight_stats[1] : 0,
             &native_backlight_stats ? native_backlight_stats[2] : 0,
             &native_backlight_stats ? native_backlight_stats[9] : 0,
             &native_cpufreq_row ? native_cpufreq_row : "");
    at = put_line(out, at, cap, row);

    snprintf(row, sizeof row,
             "[kb] st=%d setup=%d ok=%d hid=%d irq=%d reads=%d frames=%d reports=%d keys=%d err=%d bus=%d/%x code=%d pins=0x%x "
             "hidst=%d rep=%d fail=%d out=%d feat=%d last=%d",
             &native_keyboard_stats ? native_keyboard_stats[0] : 0,
             &native_keyboard_stats ? native_keyboard_stats[1] : 0,
             &native_keyboard_stats ? native_keyboard_stats[2] : 0,
             &native_keyboard_stats ? native_keyboard_stats[3] : 0,
             &native_keyboard_stats ? native_keyboard_stats[4] : 0,
             &native_keyboard_stats ? native_keyboard_stats[5] : 0,
             &native_keyboard_stats ? native_keyboard_stats[6] : 0,
             &native_keyboard_stats ? native_keyboard_stats[7] : 0,
             &native_keyboard_stats ? native_keyboard_stats[8] : 0,
             &native_keyboard_stats ? native_keyboard_stats[9] : 0,
             &native_keyboard_stats ? native_keyboard_stats[10] : 0,
             &native_keyboard_stats ? (uint32_t)native_keyboard_stats[11] : 0u,
             &native_keyboard_stats ? native_keyboard_stats[12] : 0,
             &native_keyboard_stats ? (uint32_t)native_keyboard_stats[13] : 0u,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[0] : 0,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[1] : 0,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[2] : 0,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[3] : 0,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[4] : 0,
             &native_keyboard_hid_stats ? native_keyboard_hid_stats[5] : 0);
    at = put_line(out, at, cap, row);

    snprintf(row, sizeof row,
             "[io] usb=%d/id=0x%x/smmu=0x%x/rep=0x%x/pwr=%u adsp=%d/err=%d/fw=%d/ch=0x%x bat=%d/%d%%/mv=%d/ma=%d rtc=0x%x/%u",
             &native_usb_stats ? (int32_t)native_usb_stats[0] : 0,
             &native_usb_stats ? native_usb_stats[1] : 0u,
             &native_usb_stats ? native_usb_stats[7] : 0u,
             &native_usb_stats ? native_usb_stats[8] : 0u,
             &native_usb_stats ? native_usb_stats[12] : 0u,
             &native_adsp_stats ? native_adsp_stats[0] : 0,
             &native_adsp_stats ? native_adsp_stats[1] : 0,
             &native_adsp_stats ? native_adsp_stats[7] : 0,
             &native_adsp_stats ? native_adsp_stats[11] : 0,
             &native_battery_stats ? native_battery_stats[0] : 0,
             &native_battery_stats ? native_battery_stats[1] : 0,
             &native_battery_stats ? native_battery_stats[2] : 0,
             &native_battery_stats ? native_battery_stats[3] : 0,
             &native_board_clock ? native_board_clock[0] : 0u,
             &native_board_clock ? native_board_clock[7] : 0u);
    at = put_line(out, at, cap, row);

    if (&native_dpu_stats && native_dpu_stats[0]) {
        const uint32_t frames = native_dpu_stats[6] - native_dpu_stats[5];
        const uint32_t us = native_dpu_stats[18], period = native_dpu_stats[19];
        const uint32_t hz = us ? (uint32_t)((uint64_t)frames * 1000000ULL / us) : 0;
        const uint32_t phz = period ? (1000000u / period) : 0;
        snprintf(row, sizeof row,
                 "[dpu hw] st=%u ver=0x%x frames=%u/%uus(%uHz) per=%uus(%uHz) vig0=%x/%x/%x vig1=%x/%x/%x ctl0=%x/%x/%x",
                 native_dpu_stats[0], native_dpu_stats[1], frames, us, hz, period, phz,
                 &native_dpu_pipes ? native_dpu_pipes[0] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[1] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[2] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[4] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[5] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[6] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[42] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[43] : 0u,
                 &native_dpu_pipes ? native_dpu_pipes[44] : 0u);
        at = put_line(out, at, cap, row);
    }

    if (&native_ufs_dpu_smmu && native_ufs_dpu_smmu[0]) {
        const volatile uint32_t *u = native_ufs_dpu_smmu;
        snprintf(row, sizeof row,
                 "[dpu smmu] hdr=0x%x scr0=0x%x id0=0x%x id1=0x%x s0=0x%x/%x/%x/cb=%x/sc=%x s2=0x%x/%x/%x",
                 u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[9], u[13], u[14], u[15]);
        at = put_line(out, at, cap, row);
    }

    snprintf(row, sizeof row,
             "[cpu] %.119s | ipi=%llu/%llu typer=0x%x sgi=%u,%u,%u,%u,%u,%u,%u,%u",
             &native_cpufreq_row ? native_cpufreq_row : "",
             (unsigned long long)(&armcpu_ipi_sent ? armcpu_ipi_sent : 0ULL),
             (unsigned long long)(&armcpu_ipi_interrupts ? armcpu_ipi_interrupts : 0ULL),
             &armcpu_gic_boot ? armcpu_gic_boot[3] : 0u,
             &armcpu_core_sgi ? armcpu_core_sgi[0] : 0u, &armcpu_core_sgi ? armcpu_core_sgi[1] : 0u,
             &armcpu_core_sgi ? armcpu_core_sgi[2] : 0u, &armcpu_core_sgi ? armcpu_core_sgi[3] : 0u,
             &armcpu_core_sgi ? armcpu_core_sgi[4] : 0u, &armcpu_core_sgi ? armcpu_core_sgi[5] : 0u,
             &armcpu_core_sgi ? armcpu_core_sgi[6] : 0u, &armcpu_core_sgi ? armcpu_core_sgi[7] : 0u);
    at = put_line(out, at, cap, row);

    if (&native_battery_raw && native_battery_raw[7]) {
        snprintf(row, sizeof row,
                 "[bat raw] cap=%d g1=%d/%d g2=%d/%d temp=%d ua=%d valid=0x%x st=%d full=%d design=%d cyc=%d flags=0x%x",
                 native_battery_raw[0], native_battery_raw[1], native_battery_raw[2],
                 native_battery_raw[3], native_battery_raw[4], native_battery_raw[5],
                 native_battery_raw[6], (uint32_t)native_battery_raw[7],
                 &native_battery_stats ? native_battery_stats[0] : -1,
                 &native_battery_stats ? native_battery_stats[11] : -1,
                 &native_battery_stats ? native_battery_stats[12] : -1,
                 &native_battery_stats ? native_battery_stats[13] : -1,
                 &native_battery_stats ? native_battery_stats[5] : -1);
        at = put_line(out, at, cap, row);
    }

    if (&native_audio_stats && native_audio_stats[0]) {
        snprintf(row, sizeof row,
                 "[audio] st=%d dsp=%d ans=%d h=%x tx=%d/%d amps=0x%x/lock=0x%x/err=0x%x smmu=0x%x bus=%x/%x op=%x i2cerr=%d io=%d/%d ms=%d pa=%llx",
                 native_audio_stats[0], native_audio_stats[1], native_audio_stats[2],
                 (uint32_t)native_audio_stats[3], native_audio_stats[4], native_audio_stats[5],
                 (uint32_t)native_audio_stats[6], (uint32_t)native_audio_stats[7], (uint32_t)native_audio_stats[8],
                 (uint32_t)native_audio_stats[9], (uint32_t)native_audio_stats[10], (uint32_t)native_audio_stats[11],
                 (uint32_t)native_audio_stats[12], native_audio_stats[13],
                 native_audio_stats[14] & 0xffff, (native_audio_stats[14] >> 16) & 0xffff,
                 native_audio_stats[15],
                 (unsigned long long)(&native_audio_pa ? native_audio_pa : 0ULL));
        at = put_line(out, at, cap, row);
        if (&native_audio_trim && native_audio_trim[0]) {
            for (unsigned amp = 0; amp < 4; ++amp) {
                const volatile int32_t *s = &native_audio_trim[1+amp*4];
                snprintf(row, sizeof row, "[audio trim %u] rc=%d map=%x fields=%d different=%d", amp, s[0], (uint32_t)s[1], s[2], s[3]);
                at = put_line(out, at, cap, row);
            }
        }
        if (&native_audio_tdm && native_audio_tdm[0]) {
            snprintf(row, sizeof row, "[audio tdm] open=%d cfg=%d close=%d token=%u",
                     native_audio_tdm[1], native_audio_tdm[2], native_audio_tdm[3], (uint32_t)native_audio_tdm[4]);
            at = put_line(out, at, cap, row);
        }
        if (&native_audio_amps) {
            snprintf(row, sizeof row,
                     "[audio amps] 0:%x/%x/%x/%x 1:%x/%x/%x/%x 2:%x/%x/%x/%x 3:%x/%x/%x/%x",
                     native_audio_amps[0][0], native_audio_amps[0][1], native_audio_amps[0][2], native_audio_amps[0][3],
                     native_audio_amps[1][0], native_audio_amps[1][1], native_audio_amps[1][2], native_audio_amps[1][3],
                     native_audio_amps[2][0], native_audio_amps[2][1], native_audio_amps[2][2], native_audio_amps[2][3],
                     native_audio_amps[3][0], native_audio_amps[3][1], native_audio_amps[3][2], native_audio_amps[3][3]);
            at = put_line(out, at, cap, row);
        }
        if (&native_audio_service && native_audio_service[0]) {
            snprintf(row, sizeof row,
                     "[audio-svc] st=%d open=%d/%d req=%d/%d map=%d peak=%d/%d",
                     native_audio_service[0], native_audio_service[1], native_audio_service[2],
                     native_audio_service[3], native_audio_service[4], native_audio_service[5],
                     native_audio_service[7] & 0xffff, (native_audio_service[7] >> 16) & 0xffff);
            at = put_line(out, at, cap, row);
        }
        if (&sheng_audio_diag && sheng_audio_diag()) {
            const ShengAudioDiag *d = sheng_audio_diag();
            snprintf(row, sizeof row,
                     "[audio-hal] loads=%u vol=%u sets=%u mix=%u writes=%u frames=%u gaps=%u/%u clk=%u/%d",
                     d->loads, d->volume_milli, d->volume_sets, d->mix_peak,
                     d->writes, d->frames_total, d->gaps, d->gap_frames,
                     d->host_clock, d->host_clock_result);
            at = put_line(out, at, cap, row);
        }
    }

    if (&native_mic_stats && native_mic_stats[0]) {
        snprintf(row, sizeof row,
                 "[mic] st=%d prm=%x rail=%d swr=%x link=%x slaves=%x id=%x/%x efuse=%x scp=%x tx=%x va=%x irq=%x rdto=%d ms=%d",
                 native_mic_stats[0], native_mic_stats[1], native_mic_stats[2], native_mic_stats[3],
                 native_mic_stats[4], native_mic_stats[5], native_mic_stats[6], native_mic_stats[7],
                 native_mic_stats[8], native_mic_stats[9], native_mic_stats[10], native_mic_stats[11],
                 native_mic_stats[12], native_mic_stats[14], native_mic_stats[15]);
        at = put_line(out, at, cap, row);
        if (&native_mic_capture && native_mic_capture[0]) {
            snprintf(row, sizeof row,
                     "[mic cap] st=%d status=%d asked=%d back=%d bytes=%d peak=%d mean=%d nonzero=%d",
                     native_mic_capture[0], native_mic_capture[1], native_mic_capture[2], native_mic_capture[3],
                     native_mic_capture[4], native_mic_capture[5], native_mic_capture[6], native_mic_capture[7]);
            at = put_line(out, at, cap, row);
        }
        if (&native_mic_regs) {
            snprintf(row, sizeof row,
                     "[mic regs] tx=%x/%x/%x/%x va=%x/%x/%x swr=%x/%x/%x/%x/%x/%x/%x pin=%x slew=%x",
                     native_mic_regs[0], native_mic_regs[1], native_mic_regs[2], native_mic_regs[3],
                     native_mic_regs[4], native_mic_regs[5], native_mic_regs[6], native_mic_regs[7],
                     native_mic_regs[8], native_mic_regs[9], native_mic_regs[10], native_mic_regs[11],
                     native_mic_regs[12], native_mic_regs[13], native_mic_regs[14], native_mic_regs[15]);
            at = put_line(out, at, cap, row);
        }
    }

    if (&native_touch_diag && (native_touch_diag[2] || native_touch_diag[3])) {
        snprintf(row, sizeof row,
                 "[touch] ver=0x%x pid=0x%x abs=%ux%u bit16=%u raw=%u,%u pkt=0x%08x",
                 native_touch_diag[0], native_touch_diag[1],
                 native_touch_diag[2], native_touch_diag[3], native_touch_diag[4],
                 native_touch_diag[5], native_touch_diag[6], native_touch_diag[7]);
        at = put_line(out, at, cap, row);
        if (&native_touch_wd) {
            const volatile uint32_t *w = native_touch_wd;
            snprintf(row, sizeof row, "[touchwd] polls=%u poll_frames=%u pen_retry=%u pen_ok=%u esd=%u irq_rearm=%u",
                     w[0], w[1], w[2], w[3], w[4], w[5]);
            at = put_line(out, at, cap, row);
            if (&native_touch_wake_diag) {
                const volatile uint32_t *wd = native_touch_wake_diag;
                snprintf(row, sizeof row, "[touchwake] events=%u input=%u attempts=%u reload_ok=%u reload_rc=%d reason=%u irq=%u hid=%u",
                         wd[0], wd[1], wd[2], wd[3], (int32_t)wd[4], wd[5],
                         &native_touch_irq_stats ? native_touch_irq_stats[1] : 0u,
                         &native_touch_hid_reports ? native_touch_hid_reports : 0u);
                at = put_line(out, at, cap, row);
            }
        }
    }
    if (&native_pen_frames && (native_pen_frames || native_pen_state || native_pen_init != -1)) {
        snprintf(row, sizeof row,
                 "[pen] st=%x x=%d y=%d pr=%d tilt=%d,%d dist=%d bat=%d frames=%u hid=%u init=%d/%u dev=%u",
                 (unsigned)native_pen_state, native_pen_x, native_pen_y, native_pen_pressure,
                 native_pen_tilt_x, native_pen_tilt_y, native_pen_distance, native_pen_battery,
                 native_pen_frames, native_pen_hid_reports, native_pen_init, (unsigned)native_pen_ack,
                 &native_pen_hid_started ? native_pen_hid_started : 0u);
        at = put_line(out, at, cap, row);
    }

    if (&native_wifi_stats && native_wifi_stats[0]) {
        const volatile int32_t *w = native_wifi_stats;
        snprintf(row, sizeof row,
                 "[wifi] st=%d rc=%d pci=0x%x/0x%x msi=%d fw=%d ath=%d/%d sta=%d ch=%d bss=%d mac=%06x%06x ctl=%d aps=%d ipv4=%d",
                 w[0], w[1], (uint32_t)w[2], (uint32_t)w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10],
                 (uint32_t)w[11] & 0xffffffu, (uint32_t)w[12] & 0xffffffu, w[13], w[14], w[15]);
        at = put_line(out, at, cap, row);
    }
    if (&native_wifi_boot && native_wifi_boot[0]) {
        snprintf(row, sizeof row, "[wifi boot] start=%u ready=%u power=%u scan=%u scanDone=%u join=%u link=%u addr=%u",
                 native_wifi_boot[0], native_wifi_boot[7] ? native_wifi_boot[7] - 1u : 0u,
                 native_wifi_boot[1] ? native_wifi_boot[1] - 1u : 0u, native_wifi_boot[2] ? native_wifi_boot[2] - 1u : 0u,
                 native_wifi_boot[3] ? native_wifi_boot[3] - 1u : 0u, native_wifi_boot[4] ? native_wifi_boot[4] - 1u : 0u,
                 native_wifi_boot[5] ? native_wifi_boot[5] - 1u : 0u, native_wifi_boot[6] ? native_wifi_boot[6] - 1u : 0u);
        at = put_line(out, at, cap, row);
    }
    if ((&native_wcn_pwr && native_wcn_pwr[0]) || (&native_wifi_rf && native_wifi_rf[0])) {
        const volatile int32_t *pwk = &native_wcn_pwr ? native_wcn_pwr : 0;
        const volatile int32_t *rf = &native_wifi_rf ? native_wifi_rf : 0;
        snprintf(row, sizeof row, "[wcn] pwr=%d/%d/%d/%d/%d/%d/%d rf=%d/%d/%x/%x/%d fw=%x",
                 pwk ? pwk[0] : 0, pwk ? pwk[1] : 0, pwk ? pwk[2] : 0, pwk ? pwk[3] : 0,
                 pwk ? pwk[4] : 0, pwk ? pwk[5] : 0, pwk ? pwk[6] : 0,
                 rf ? rf[0] : 0, rf ? rf[1] : 0, (uint32_t)(rf ? rf[2] : 0), (uint32_t)(rf ? rf[3] : 0), rf ? rf[4] : 0,
                 (uint32_t)(rf ? rf[5] : 0));
        at = put_line(out, at, cap, row);
    }
    if (&native_cpufreq_sleep && native_cpufreq_sleep[0]) {
        snprintf(row, sizeof row, "[sleep vote] cpu_q=%u cpu_r=%u cpu=%u/%u/%u l3=%u gpu_in=%u gpu_out=%u gpu_fail=%u gpu_ok=%u",
                 native_cpufreq_sleep[0], native_cpufreq_sleep[1], native_cpufreq_sleep[2], native_cpufreq_sleep[3],
                 native_cpufreq_sleep[4], native_cpufreq_sleep[5],
                 &native_gpu_sleep ? native_gpu_sleep[0] : 0u, &native_gpu_sleep ? native_gpu_sleep[1] : 0u,
                 &native_gpu_sleep ? native_gpu_sleep[2] : 0u, &native_gpu_sleep ? native_gpu_sleep[3] : 0u);
        at = put_line(out, at, cap, row);
    }
    if (&sheng_wifi_sleep_ps_stats && (sheng_wifi_sleep_ps_stats[0] || sheng_wifi_sleep_ps_stats[1])) {
        snprintf(row, sizeof row, "[wifi ps] on=%u off=%u applied=%u fail=%u",
                 sheng_wifi_sleep_ps_stats[0], sheng_wifi_sleep_ps_stats[1],
                 sheng_wifi_sleep_ps_stats[2], sheng_wifi_sleep_ps_stats[3]);
        at = put_line(out, at, cap, row);
    }
    if (&sheng_wifi_sleep_stats && (sheng_wifi_sleep_stats[0] || sheng_wifi_sleep_stats[1])) {
        snprintf(row, sizeof row, "[wifi sleep] off=%u on=%u m3_entered=%u last_m3=%u now_off=%u",
                 sheng_wifi_sleep_stats[0], sheng_wifi_sleep_stats[1],
                 sheng_wifi_sleep_stats[4], sheng_wifi_sleep_stats[5], sheng_wifi_sleep_stats[3]);
        at = put_line(out, at, cap, row);
    }
    if (&native_liuqin_wifi_log && __atomic_load_n(native_liuqin_wifi_log,__ATOMIC_ACQUIRE)) {
        at = put_line(out, at, cap, "[wifi log]");
        at = put_line(out, at, cap, native_liuqin_wifi_log);
    }

    if (&native_bluetooth_stats && native_bluetooth_stats[0]) {
        const volatile uint64_t *b = native_bluetooth_stats;
        snprintf(row, sizeof row,
                 "[bluetooth] st=%llu err=%lld step=%llu chip=%llx/%llx/%llx fw=%llx/%llx/%llx tx=%llu rx=%llu pwr=%llu",
                 (unsigned long long)b[0], (long long)b[1], (unsigned long long)b[14],
                 (unsigned long long)b[17], (unsigned long long)b[18], (unsigned long long)b[19],
                 (unsigned long long)b[11], (unsigned long long)b[12], (unsigned long long)b[13],
                 (unsigned long long)b[3], (unsigned long long)b[4], (unsigned long long)b[20]);
        at = put_line(out, at, cap, row);
        if (&native_bluetooth_boot_state && &native_bluetooth_processes) {
            snprintf(row, sizeof row,
                     "[bt boot] pins=%x/%x rx0=%u tlv=%u/%u hwerr=%x procs=%u(%u)/%u(%u)",
                     native_bluetooth_boot_state[0], native_bluetooth_boot_state[2],
                     native_bluetooth_boot_state[1],
                     native_bluetooth_boot_state[10] & 0xffffu, native_bluetooth_boot_state[10] >> 16,
                     native_bluetooth_boot_state[11],
                     native_bluetooth_processes[0], native_bluetooth_processes[1],
                     native_bluetooth_processes[2], native_bluetooth_processes[3]);
            at = put_line(out, at, cap, row);
        }
        snprintf(row, sizeof row,
                 "[bluetooth uart] fault=%llx/%llx/%llx/%llx malformed=%llu unmatched=%llu dma=%llu/%llu err=%llu/%llu",
                 (unsigned long long)b[22], (unsigned long long)b[23],
                 (unsigned long long)b[24], (unsigned long long)b[25],
                 (unsigned long long)b[26], (unsigned long long)b[27],
                 (unsigned long long)b[28], (unsigned long long)b[29],
                 (unsigned long long)b[15], (unsigned long long)b[16]);
        at = put_line(out, at, cap, row);
        if (&native_bluetooth_ibs) {
            const volatile uint64_t *ibs = native_bluetooth_ibs;
            snprintf(row, sizeof row,
                     "[bluetooth ibs] wake_ind=%llu wake_ack=%llu sleep_ind=%llu rev=%llu ref=%llu unarm=%llu cto=%llu wakes=%llu",
                     (unsigned long long)ibs[0], (unsigned long long)ibs[1],
                     (unsigned long long)ibs[2], (unsigned long long)ibs[3],
                     (unsigned long long)ibs[4], (unsigned long long)ibs[5],
                     (unsigned long long)ibs[6], (unsigned long long)ibs[7]);
            at = put_line(out, at, cap, row);
        }
        if (&native_bluetooth_discovery) {
            const volatile uint32_t *d = native_bluetooth_discovery;
            snprintf(row, sizeof row,
                     "[bluetooth scan] sent/reply/status inq=%u/%u/%u leg-p=%u/%u/%u leg-e=%u/%u/%u ext-p=%u/%u/%u ext-e=%u/%u/%u rep=%u/%u/%u",
                     d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8],
                     d[9], d[10], d[11], d[12], d[13], d[14], d[15], d[16], d[17]);
            at = put_line(out, at, cap, row);
        }
    }

    if (&native_iokit_busy_text && native_iokit_busy_text[0][0]) {
        snprintf(row, sizeof row, "[iokit] %.190s", native_iokit_busy_text[0]);
        at = put_line(out, at, cap, row);
    }

    if (&native_liuqin_gpu_log && native_liuqin_gpu_log[0]) {
        at = put_line(out, at, cap, "[gpu log]");
        at = put_line(out, at, cap, native_liuqin_gpu_log);
    }
    return at;
}

static void writer(void *arg, wait_result_t wait_result)
{
    (void)arg;
    (void)wait_result;
    thread_set_thread_name(current_thread(), "liuqin-log");
    boot_log_state = 1;
    uint64_t first = 0, blocks = 0;
    const char *why = "open failed";
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        if (native_ufs_log_open(&first, &blocks, &why)) break;
        IOSleep(500);
    }
    if (!blocks || blocks <= LogSlotFirst + LogSlotBlocks) {
        boot_log_open_refusal = why ? why : "window unavailable";
        boot_log_state = 3;
        return;
    }
    boot_log_first_lba = first;
    const uint32_t slot_count = (uint32_t)((blocks - LogSlotFirst) / LogSlotBlocks);
    static struct boot_log_header h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, "SHLOG001", 8);
    h.version = 5;
    h.header_bytes = sizeof h;
    h.boot_id = log_ticks();
    h.first_lba = first;
    h.window_blocks = (uint32_t)blocks;
    h.msg_first = LogMsgFirst;
    h.msg_blocks = LogMsgBlocks;
    h.slot_first = LogSlotFirst;
    h.slot_blocks = LogSlotBlocks;
    h.slot_count = slot_count;
    h.gpt_open = h.gpt_last = native_ufs_store_gpt_check();
    char tag[32] = "liuqin";
    PE_parse_boot_argn("build-tag", tag, sizeof tag);
    tag[sizeof tag - 1] = '\0';
    strlcpy(h.tag, tag, sizeof h.tag);

    uint64_t freq = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (!freq) freq = 19200000ULL;
    const uint64_t start = log_ticks();

    boot_log_live = &h;
#if XNU_TARGET_OS_OSX
    if (boot_log_panic_buffer) liuqin_panic_sink = liuqin_panic_log;
#endif
    boot_log_state = 2;
    uint32_t errors = 0;
    uint64_t hci_committed = 0;
    uint32_t bluetooth_log = 0;
    PE_parse_boot_argn("log-bluetooth", &bluetooth_log, sizeof bluetooth_log);
    const size_t hci_reserve = (bluetooth_log >= 3 && &sheng_bluetooth_hci_dump) ? 16384 : 0;

    for (;;) {
        if (boot_log_panicked) return;
        const uint64_t began = log_ticks();
        const unsigned now = (unsigned)((began - start) / freq);
        int ok = 1;

        if (boot_log_msg_ring) msg_stream_round(&h.msg_resyncs);

        memset(boot_log_buffer, 0, LogSlotBlocks * LogBlock);
        size_t text = compose_slot((char *)boot_log_buffer, LogSlotBlocks * LogBlock - hci_reserve, h.slots_written, now, h.tag, freq);
        uint64_t hci_next = hci_committed;
        if (hci_reserve) {
            text += sheng_bluetooth_hci_dump((char *)boot_log_buffer + text, LogSlotBlocks * LogBlock - text, &hci_next);
        }
        uint32_t slot_used = (uint32_t)(text / LogBlock + 1);
        if (slot_used > LogSlotBlocks) slot_used = LogSlotBlocks;
        ok &= native_ufs_log_write(LogSlotFirst + (uint64_t)(h.slots_written % slot_count) * LogSlotBlocks, slot_used, boot_log_buffer);

        if (!boot_log_msg_ring) {
            h.msg_bytes = copy_msgbuf(boot_log_buffer);
            ok &= native_ufs_log_write(LogMsgFirst, LogMsgBlocks, boot_log_buffer);
            h.msg_mode = 0;
        } else {
            ok &= msg_stream_write();
            const uint64_t cap = (uint64_t)LogMsgBlocks * LogBlock;
            const uint64_t head = msg_stream.written;
            h.msg_mode = 1;
            h.msg_head_lo = (uint32_t)head;
            h.msg_head_hi = (uint32_t)(head >> 32);
            h.msg_bytes = (uint32_t)(head < cap ? head : cap);
        }

        if (ok) {
            ++h.slots_written;
            hci_committed = hci_next;
        } else {
            ++h.write_errors;
        }

        h.uptime_s = now;
        h.rounds = ++boot_log_rounds;
        h.state = boot_log_state;
        if (!(h.rounds % 30)) h.gpt_last = native_ufs_store_gpt_check();
        if (boot_log_panicked) return;

        memset(boot_log_buffer, 0, LogBlock);
        memcpy(boot_log_buffer, &h, sizeof h);
        ok &= native_ufs_log_write(0, 1, boot_log_buffer);
        ok &= native_ufs_log_sync();

        if (!ok) boot_log_errors = ++errors;
        else errors = 0;
        if (errors >= LogMaxErrors) {
            boot_log_state = 3;
            return;
        }
        if (h.gpt_last != h.gpt_open) {
            boot_log_state = 4;
            return;
        }
        IOSleep(LogPeriodMs);
    }
}

static void liuqin_panic_log(const char *data, size_t bytes)
{
    if (__atomic_exchange_n(&boot_log_panicked, 1, __ATOMIC_ACQ_REL)) return;
    const struct boot_log_header *live = boot_log_live;
    if (!live || !boot_log_panic_buffer || !native_ufs_log_panic()) return;
    struct boot_log_header h = *live;
    h.msg_bytes = copy_msgbuf(boot_log_panic_buffer);
    if (data && bytes) {
        const size_t cap = LogMsgBlocks * LogBlock;
        if (bytes > cap/2) bytes = cap/2;
        size_t keep = h.msg_bytes;
        if (keep + bytes + 1 > cap) keep = cap - bytes - 1;
        memmove(boot_log_panic_buffer, boot_log_panic_buffer + h.msg_bytes - keep, keep);
        boot_log_panic_buffer[keep++] = '\n';
        memcpy(boot_log_panic_buffer + keep, data, bytes);
        h.msg_bytes = (uint32_t)(keep + bytes);
    }
    h.msg_mode = 0;
    h.rounds++;
    h.state = 5;
    if (!native_ufs_log_write(LogMsgFirst, LogMsgBlocks, boot_log_panic_buffer)) return;
    memset(boot_log_panic_buffer, 0, LogBlock);
    memcpy(boot_log_panic_buffer, &h, sizeof h);
    if (!native_ufs_log_write(0, 1, boot_log_panic_buffer)) return;
    if (!native_ufs_log_sync()) ++boot_log_errors;
}

void boot_log_marker(unsigned slot, const char *text)
{
    if (!boot_log_first_lba || slot > 14 || !&native_ufs_log_mark) return;
    static uint8_t mark[4096];
    memset(mark, 0, sizeof mark);
    int n = snprintf((char *)mark, 256, "LQMARK01 slot=%u round=%u text=%s", slot, boot_log_rounds, text ? text : "");
    (void)n;
    if (slot <= 3) {
        if (&native_ufs_log_write) {
            (void)native_ufs_log_write(8177 + slot, 1, mark);
            (void)native_ufs_log_sync();
        }
    } else {
        (void)native_ufs_log_mark(8177 + slot, mark);
    }
}

void boot_log_panic_flush(void)
{
    liuqin_panic_log(NULL, 0);
}

void boot_log_tick(unsigned now)
{
    (void)now;
    if (__atomic_exchange_n(&boot_log_started, 1, __ATOMIC_ACQ_REL)) return;
    uint32_t mode = 0;
    if (!PE_parse_boot_argn("log", &mode, sizeof mode) || mode != 1) return;
    boot_log_buffer = (uint8_t *)IOMallocAligned(LogMsgBlocks * LogBlock, LogBlock);
    if (!boot_log_buffer) {
        boot_log_open_refusal = "no log buffer memory";
        boot_log_state = 3;
        return;
    }
    boot_log_panic_buffer = (uint8_t *)IOMallocAligned(LogMsgBlocks * LogBlock, LogBlock);
    boot_log_msg_ring = (uint8_t *)IOMallocAligned(LogMsgBlocks * LogBlock, LogBlock);
    if (boot_log_msg_ring) memset(boot_log_msg_ring, 0, LogMsgBlocks * LogBlock);
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start_priority(writer, 0, BASEPRI_KERNEL, &thread) == KERN_SUCCESS)
        thread_deallocate(thread);
}

void boot_log_checkpoint(const char *tag)
{
    (void)tag;
}

/* Kernel-wide Qualcomm TrustZone SMC and PAS transaction serialization so
 * AdspProbe (PAS 1) and LiuqinAdreno ZAP (PAS 13) never race inside TZ. */
static volatile int liuqin_scm_lock_state;
static volatile int liuqin_pas_lock_state;

void native_liuqin_scm_lock(void)
{
    while (__atomic_exchange_n(&liuqin_scm_lock_state, 1, __ATOMIC_ACQUIRE))
        IOSleep(5);
}

void native_liuqin_scm_unlock(void)
{
    __atomic_store_n(&liuqin_scm_lock_state, 0, __ATOMIC_RELEASE);
}

void native_liuqin_pas_lock(void)
{
    while (__atomic_exchange_n(&liuqin_pas_lock_state, 1, __ATOMIC_ACQUIRE))
        IOSleep(10);
}

void native_liuqin_pas_unlock(void)
{
    __atomic_store_n(&liuqin_pas_lock_state, 0, __ATOMIC_RELEASE);
}
