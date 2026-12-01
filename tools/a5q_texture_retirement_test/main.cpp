// A5q: deferred texture/EFB retirement must wait for all in-flight frame-slot fences.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

constexpr int kFrames = 3;

struct Fence
{
    uint64_t completed = 0; // last signaled submission id
};

struct Img
{
    int id = 0;
    uint64_t retireAfter = 0; // destroy only when all slots completed >= this
    bool destroyed = false;
};

struct RetireModel
{
    Fence slots[kFrames]{};
    std::vector<Img> retire;
    int nextId = 1;
    uint64_t submitId = 0;

    int UploadReplace(int /*oldView*/, uint64_t currentSubmit)
    {
        // Old image may still be sampled by any slot whose fence < currentSubmit.
        Img old;
        old.id = nextId++;
        old.retireAfter = currentSubmit; // safe after this submit completes on all slots that used it
        // Conservative A5q rule: wait until EVERY slot has completed >= retireAfter.
        retire.push_back(old);
        return nextId++; // new view
    }

    void Signal(int slot, uint64_t sid) { slots[slot].completed = sid; }

    void WaitAllAtLeast(uint64_t need)
    {
        for (int i = 0; i < kFrames; i++)
            if (slots[i].completed < need)
                slots[i].completed = need; // model vkWaitForFences on all
    }

    int DestroyReady()
    {
        int n = 0;
        for (auto& im : retire)
        {
            if (im.destroyed) continue;
            bool ok = true;
            for (int i = 0; i < kFrames; i++)
                if (slots[i].completed < im.retireAfter)
                    ok = false;
            if (ok)
            {
                im.destroyed = true;
                n++;
            }
        }
        return n;
    }
};

int main()
{
    // Present-fence-only retirement is insufficient when another slot is still in flight.
    {
        RetireModel m;
        m.submitId = 1;
        m.Signal(0, 1); // slot 0 finished submit 1
        m.UploadReplace(0, 1);
        // Bug pattern: only wait slot 0 / present fence, destroy while slot 1 still at 0.
        if (m.DestroyReady() != 0) return Fail("must not destroy while other slots lag");
        m.WaitAllAtLeast(1);
        if (m.DestroyReady() != 1) return Fail("destroy after all slots catch up");
    }

    // Multi-replacement: later retire queue entries need higher completion.
    {
        RetireModel m;
        m.Signal(0, 0);
        m.Signal(1, 0);
        m.Signal(2, 0);
        m.UploadReplace(0, 5);
        m.UploadReplace(0, 7);
        m.WaitAllAtLeast(5);
        if (m.DestroyReady() != 1) return Fail("only first retire ready at 5");
        m.WaitAllAtLeast(7);
        if (m.DestroyReady() != 1) return Fail("second retire ready at 7");
        int left = 0;
        for (auto& im : m.retire)
            if (!im.destroyed) left++;
        if (left != 0) return Fail("all retired");
    }

    // DeviceWaitIdle-every-upload is rejected as the product fix; model allows overlap
    // until the governing completion, then destroys — no per-upload global idle.
    {
        RetireModel m;
        m.UploadReplace(0, 3);
        m.Signal(0, 3);
        m.Signal(1, 2); // still behind
        m.Signal(2, 3);
        if (m.DestroyReady() != 0) return Fail("partial slots insufficient");
        m.Signal(1, 3);
        if (m.DestroyReady() != 1) return Fail("all slots at 3");
    }

    // Deadlock class: never wait a fence that was Reset but not yet submitted
    // (EnsureFrameRecording / open CB). Production tracks s_frameFenceSubmitted[].
    {
        bool submitted[3] = {true, false, true}; // slot 1 open/recording
        bool recording[3] = {false, true, false};
        int waited = 0;
        for (int i = 0; i < 3; i++)
        {
            if (!submitted[i] || recording[i]) continue;
            waited++;
        }
        if (waited != 2) return Fail("must skip unsubmitted/recording fences");
    }

    std::printf("scr_a5q_texture_retirement_test: ok\n");
    return 0;
}
