#pragma once
#include <cstdint>

// Timed hardware events. Callbacks always run on the guest thread (from
// ppc_check_irq / idle wait), never on the timer thread.
typedef void (*SchedCallback)(uint64_t userdata, int64_t lateTicks);

int Sched_RegisterEvent(const char* name, SchedCallback cb);
void Sched_ScheduleAt(int event, uint64_t tb, uint64_t userdata = 0);
void Sched_ScheduleIn(int event, uint64_t ticks, uint64_t userdata = 0);
void Sched_Cancel(int event);
void Sched_RunDue();

void Sched_Init();
void Sched_Kick();
void Sched_IdleWait();

// Idle-wait report (--perf): wall time the guest spent with every thread blocked,
// split by what ended the wait. Index with SchedIdleCause; values are taken (reset).
enum SchedIdleCause
{
    IDLE_PE_FINISH, IDLE_PE_TOKEN, IDLE_VI, IDLE_AUDIO, IDLE_DISC, IDLE_IPC, IDLE_INPUT,
    IDLE_OTHER_PI, IDLE_ALARM, IDLE_TIMEOUT, IDLE_CAUSE_COUNT
};
extern const char* const g_schedIdleCauseNames[IDLE_CAUSE_COUNT];
void Sched_TakeIdleStats(uint64_t ns[IDLE_CAUSE_COUNT], uint64_t n[IDLE_CAUSE_COUNT]);
void Sched_WakeIdle();
// Runs fn on the game thread at the start of every Sched_RunDue (I/O completions).
void Sched_AddPollHook(void (*fn)());
