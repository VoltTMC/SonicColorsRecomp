# A7r — Frame Recording and Ordering

1. First sealed op after idle/`EndFrame` opens a frame (`BeginFrame`).
2. Commands append with monotonic `ordinal` within `frameId`.
3. Relative order of Clear / Draw / EFB / XFB matches GX-thread call order.
4. `PresentXfb` records, executes, then `EndFrame` (frame boundary).
5. Failed `Record*` does not append (no partial publish).
6. `CancelFrame` drops the open frame’s CPU command list.
7. After `EndFrame`, per-command payloads are discarded; sealed counts + merged retains remain on `LastSealedFrame`.

Commands cannot migrate across frames: each carries `frameId` assigned at record time.
