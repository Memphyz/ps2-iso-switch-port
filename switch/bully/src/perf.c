/* perf.c -- clock keeper and frame-rate log
 *
 * cpu_mhz / gpu_mhz in config.txt: 0 = leave to the system, N = at least N MHz.
 * The system drops the clocks after HOME, sleep or a dock change, so a thread
 * checks them every second. The same thread writes fps.log: the frame path only
 * counts, and the SD card is never touched from it.
 */
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <switch.h>

#include "config.h"
#include "perf.h"

static u64 s_last_tick;
static u32 s_frames, s_worst_us, s_slow;

void perf_frame(void)
{
  const u64 now = armGetSystemTick();
  if (s_last_tick)
  {
    const u32 us = (u32)(armTicksToNs(now - s_last_tick) / 1000);
    if (us > __atomic_load_n(&s_worst_us, __ATOMIC_RELAXED))
      __atomic_store_n(&s_worst_us, us, __ATOMIC_RELAXED);
    if (us > 45000)
      __atomic_add_fetch(&s_slow, 1, __ATOMIC_RELAXED);
  }
  s_last_tick = now;
  __atomic_add_fetch(&s_frames, 1, __ATOMIC_RELAXED);
}

// Raises a clock to at least want_mhz; returns the rate in use. A rate the
// console refuses (1963 needs an unlocking kip) is not asked for again.
static u32 keep_clock(PcvModuleId module, int *want_mhz)
{
  ClkrstSession s;
  u32 hz = 0;
  if (R_FAILED(clkrstOpenSession(&s, module, 3)))
    return 0;
  clkrstGetClockRate(&s, &hz);
  while (*want_mhz > 0 && hz / 1000000 < (u32)*want_mhz)
  {
    // the table's own rate is 1963.5 MHz
    clkrstSetClockRate(&s, *want_mhz == 1963 ? 1963500000u : (u32)*want_mhz * 1000000u);
    clkrstGetClockRate(&s, &hz);
    if (hz / 1000000 + 2 >= (u32)*want_mhz || module != PcvModuleId_CpuBus || *want_mhz <= 1785)
      break;
    *want_mhz = 1785;
  }
  clkrstCloseSession(&s);
  return hz / 1000000;
}

static void *perf_thread(void *arg)
{
  (void)arg;
  FILE *f = config.fps_log ? fopen("fps.log", "w") : NULL;
  const bool clk = R_SUCCEEDED(clkrstInitialize());
  u64 last = armGetSystemTick();
  int cpu_want = config.cpu_mhz, gpu_want = config.gpu_mhz, emc_want = config.emc_mhz;
  if (f)
    setvbuf(f, NULL, _IOFBF, 16384);
  if (f)
    fprintf(f, "res=%dx%d clarity=%d shadows=%d gl_thread=%d want cpu=%d gpu=%d clkrst=%d\n", screen_width, screen_height,
            config.clarity, config.shadows, config.gl_thread, config.cpu_mhz, config.gpu_mhz, clk);
  for (unsigned n = 1;; n++)
  {
    svcSleepThread(1000000000ull);
    const u32 cpu = clk ? keep_clock(PcvModuleId_CpuBus, &cpu_want) : 0;
    const u32 gpu = clk ? keep_clock(PcvModuleId_GPU, &gpu_want) : 0;
    const u32 emc = clk ? keep_clock(PcvModuleId_EMC, &emc_want) : 0;
    if (!f || n % 5)
      continue;
    const u64 now = armGetSystemTick();
    const double s = armTicksToNs(now - last) / 1e9;
    last = now;
    const struct mallinfo m = mallinfo();
    fprintf(f, "t=%u fps=%.1f worst_ms=%.1f slow=%u cpu=%u gpu=%u emc=%u heap_used_mb=%zu heap_top_mb=%zu\n", n,
            __atomic_exchange_n(&s_frames, 0, __ATOMIC_RELAXED) / s,
            __atomic_exchange_n(&s_worst_us, 0, __ATOMIC_RELAXED) / 1000.0, __atomic_exchange_n(&s_slow, 0, __ATOMIC_RELAXED), cpu,
            gpu, emc, (size_t)m.uordblks >> 20, (size_t)m.arena >> 20);
    if (n % 60)
      continue;
    fclose(f); // a card write stalls the game ~150 ms: once a minute, not every line
    f = fopen("fps.log", "a");
    if (f)
      setvbuf(f, NULL, _IOFBF, 16384);
  }
  return NULL;
}

void perf_start(void)
{
  pthread_t t;
  if (pthread_create(&t, NULL, perf_thread, NULL) == 0)
    pthread_detach(t);
}
