# A140 Phase One baseline (profile_r1 on d01610d, A139 chunk 256)
Source: out/a140_repro/profile_r1/run.log (n=3009 XFBs final A4n)

## status
status: target uncapped | simulation_hz 16.2 | unique_xfb 16.2 | unique_frames_presented 16.2 | present_calls 16.2 | unique_mid 0.0 | mid_poseOk 0.0 | mid_gx 0.0 | mid_ms 0.00 | guest_vi_hz 60.01 | display_refresh_hz 120 | vsync off+tear | present 4.42 ms | GPU blit 0.00 ms | draws/xfb 2481

## A4n
A4n-present: n=3009 chain=1 async=0 drawFlushMs=2266.6 presentWaitMs=0.0 xfUp=1690031 xfDedup=6 xfBytes=11248846336 xfMemcpyMs=494.0 descUp=502462 descHit=0 gpuEfbMs=0.0 (n=0) gpuPresentMs=0.0

## A5e
A5e-present: fifoIn=402913393 topDecoded=402913331 dlDecoded=1177164640 cmds=81957858 draws=31557598 dl=4049688 xf=10749293 bp=23866729 bpNop=16945519 cp=14330049 directXf=2086018 pos=99827 nrm=1 tex=565588 directBp=4788513 blend=207878 z=144224 tev=521116 peBit=6018 flush=4 flushSkip=72175 scale=114785 inval=36086 ksel=0 texObj=620386 texObjBp=3722316 tlut=0 idxXf=1420602 idxPos=1326081 idxNrm=94521 idxTex=0 idxLight=0 fallback=0 dlRec=0 avoided=60655758 gatherMs=2440.0 topDecodeMs=55237.0 nestDecodeMs=20599.0 typedMs=18446744067624.4 catMs cp=370.6 xfImm=1807.4 xfIdx=1620.7 bp=33285.5 dl=20932.1 draw=11787.3

## A104 bp
A104-present: bpDispatchCmds=23866729 bpDispatchMs=1318.7 bpHandlerMs=34733.1 bpFlushMs=7645.2 bpOnBpMs=24594.5

## A5k
A5k-present: flushIdx=1030545 flushOther=1768363 empty=338222 nonEmpty=2460686 batches=2460686 verts=178930317 idx=317867355 maxV=7090 maxI=13260 texDecMs=58.2 texSkip=2563774 texMaps=608 prepMs=5118.7 submitMs=11040.1 bodyMs=16217.1 vk=2460686 d3d=0

## A136
A136-present: early=1 submits=7996 rotateWaitMs=8.4 midFlush=7996 drawFlushMs=2266.6 chunk=256

## A139
A139-present: opt=1 chunk=256 earlySub=7996 rotateWaitMs=8.4 drawFlushMs=2266.6 fenceReady=17021

## A5l
A5l-present: draws=2460686 drawMs=3746.3 shMs=393.2 xfMs=727.8 texMs=318.2 descMs=416.1 copyMs=534.5 pipeMs=271.7 recMs=531.9 flushWaitMs=0.0 midFlush=7996 stickyFull=1114255 stickyPart=843969 stickyMiss=502462 descUp=502462 pipeSkip=2153638 vpSkip=2404666 scSkip=2403974 pipeHit=2460429 pipeMiss=257 drawOpt=1

## Per-XFB (n=3009)
| metric | total | /XFB |
|---|---:|---:|
| topDecodeMs | 55237.0 | 18.357 |
| nestDecodeMs | 20599.0 | 6.846 |
| cat draw | 11787.3 | 3.917 |
| bpFlushMs | 7645.2 | 2.541 |
| A5k prepMs | 5118.7 | 1.701 |
| A5k submitMs | 11040.1 | 3.669 |
| A5k bodyMs | 16217.1 | 5.390 |
| drawFlushMs | 2266.6 | 0.753 |

## BP flush attribution (hottest flushMs)
| reg | writes/XFB | changes/XFB | flushMs/XFB | cpuMs/XFB |
|---|---:|---:|---:|---:|
| 0xe2 | 485.8 | 321.1 | 0.736 | 0.793 |
| 0xe3 | 1202.2 | 258.6 | 0.148 | 0.255 |
| 0x41 | 200.6 | 20.6 | 0.041 | 0.058 |
| 0xe4 | 334.5 | 200.6 | 0.029 | 0.065 |
| 0xf6 | 246.7 | 35.3 | 0.007 | 0.026 |
| 0xc1 | 214.4 | 32.2 | 0.004 | 0.020 |
| 0xe5 | 749.4 | 207.9 | 0.001 | 0.068 |
| 0x30 | 334.5 | 255.8 | 0.000 | 0.042 |
| 0xfe | 952.1 | 952.1 | 0.000 | 0.000 |
| 0xe7 | 508.2 | 127.0 | 0.000 | 0.045 |
| 0x31 | 296.3 | 255.5 | 0.000 | 0.037 |
| 0xe6 | 254.1 | 127.0 | 0.000 | 0.025 |

## Diagnosis
- nestDecode ≈ 6.8 ms/XFB inside topDecode ≈ 18.4 ms/XFB.
- bpFlushMs ≈ 2.54 ms/XFB; cat draw ≈ 3.92 ms/XFB; serial nested CPU.
- Flush hottest on TEV 0xE2/E3 (first post-draw BP). prepMs≈1.7 submitMs≈3.7.
- A140: sticky InputSnapshot + Flush prep reuse (tex/vp/VS) when gens match; ExpandGx reserve.
