# MDI input ("modulator mode", `--mdiin`) for the Dream transmitter

Status: implemented (first version), tested in loopback with the wscs content server. Date: 2026-11-30.

Implementation notes:
- `src/MDI/MDISource.{h,cpp}`: `CMDISource` (DCP/PFT in, tag decoding) and `CMDIFeeder` with the three
  source modules. FAC, SDC and MSC are asked for by different modules at different moments (the
  interleaver asks for the MSC ahead of the FAC, the SDC before the first FAC of a super frame), so
  every one has its own position in a queue of logical frames. The SDC is taken from the next logical
  frame which carries an `sdc_` tag (TS 102 820: mandatory only in every third packet).
- The FAC identity of the content server is passed through unchanged (ES 201 980: `00` = first FAC,
  AFS index valid).
- Console: no `DISPLAY` means console mode, a status line every 10 s. With a display, a small window
  (`src/GUI-QT/MDITxDlg`): address, output, Start/Stop, live channel and frame counters.
- `dream -t --mdiin <addr> [-O <out>]`; `--mdiin` alone also selects the transmitter.

## Goal

Dream's transmitter builds one service on one stream from local audio. Multi-service, audio plus
data (slideshow) and stream splits are the job of a content server. We use the open source BBC
content server (`git@github.com:rafael2k/wscs.git`, `mdigen`), and Dream takes its multiplex over
MDI and only does the modulation:

    mdigen (content server)  --MDI/DCP (PFT/AF over UDP, TCP or file)-->  dream --mdiin  -->  OFDM out

Today `--mdiin` only prints "modulator mode not implemented yet" (`src/util/Settings.cpp`).

## What already exists in Dream

`src/MDI` was written for the receiver (`--rsiin`, the receiver reads RSCI/MDI instead of demodulating):

- `CUpstreamDI` (`MDIRSCI.cpp`): `SetOrigin()` opens a file or UDP/TCP source, PFT reassembly
  (`Pft.cpp`), AF packets queued in `CMDIInBuffer`.
- `CTagPacketDecoderMDI`: decodes the tags `ptyp`, `dlfc`, `*fac`, `*sdc`, `robm`, `strN`, `sdci`.
- `CDecodeRSIMDI::ProcessDataInternal`: checks `dlfc` for duplicates and out-of-order packets, copies
  FAC (72 bits), SDC (any bit length) and stream bytes into output vectors.
- `CFACReceive::FACParam` and `CSDCReceive::SDCParam` turn FAC and SDC bits into `CParameter`
  (robustness mode, spectrum occupancy, MSC mode, protection, services, stream lengths, audio params).

So the parser, the PFT reassembly, the sockets and the FAC/SDC-to-parameters decoders can be reused.
No MDI parser has to be written.

## Transmit chain, what is replaced

Current (`CDRMTransmitter::process`):

    ReadData -> AudioSourceEncoder -> MSCMLCEncoder -> SymbInterleaver ----------\
    GenerateFACData -> FACMLCEncoder ---------------------------------------------> OFDMCellMapping -> OFDMModulation -> TransmitData
    GenerateSDCData -> SDCMLCEncoder --------------------------------------------/

New MDI mode: the three generators (`ReadData`/`AudioSourceEncoder`, `GenerateFACData`,
`GenerateSDCData`) are replaced by one source module, `CMDISource`. Everything from the MLC
encoders on stays unchanged.

    CMDISource: DCP/PFT in -> tag decode -> { FAC bits (72), SDC bits, MSC stream bytes (per stream) }
        FAC bits  -> FACMLCEncoder (as GenerateFACData's output)
        SDC bits  -> SDCMLCEncoder (as GenerateSDCData's output)
        MSC bytes -> MSCMLCEncoder (as AudioSourceEncoder's output, one block of A+B bytes per frame)

The MSC buffer is the existing `AudSrcBuf` layout: part A bytes then part B bytes for each stream,
exactly `iLenPartA + iLenPartB` per 400 ms frame (the content server already produces this in `strN`).

## Parameters come from the stream

The transmitter's `CParameter` is built from the received FAC/SDC, not from `Dream.ini`:

1. Wait for the first valid frame (FAC, and SDC when it is present: the SDC goes out once per
   superframe, not in every frame).
2. `CFACReceive::FACParam` gives robustness mode, spectrum occupancy, interleaver depth, MSC and SDC
   coding scheme, number of services. `robm` tag gives the mode.
3. `CSDCReceive::SDCParam` gives protection levels, stream lengths (type 1), services and audio
   configuration (type 9 incl. xHE-AAC), labels.
4. Then `InitCellMapTable`, and `Init()` of the MLC, interleaver and cell mapping modules, as
   `CDRMTransmitter::Init` does now.
5. Re-init if FAC/SDC content changes the channel configuration (reconfiguration index); until then
   frames that do not match the configured sizes are dropped (counted in the log).

Local settings stay local: output device, sample rate, carrier offset, I/Q format, amplified output.

## Timing

The transmitter is clocked by its sample clock (the sound card, or the radio which reads its output),
the content server by its own clock (`transmission_offset` in `services.xml`, on the PC's system
clock). The two are not the same: a sound card crystal can be some 100 ppm off, and 300 ppm is one
400 ms frame every 22 minutes. Without care the transmitter either runs out of frames (a hole in the
signal: radiod then sends 0.5 s of silence while it primes its queue again, and the receivers lose
sync for several seconds) or its queue grows without end. (On the bench on 2026-12-01 the sBitx
WM8731 at caldono ran about +300 ppm fast against the NTP-disciplined PC running the content
server: the loop peaked at +346 ppm while it brought the latency back to target, and ended a
15 minute over at +325 ppm. An earlier reading of about 0 ppm came from the first version's
disturbed start and was wrong.)

What the transmitter does (`CMDIFeeder`, `CTransmitData`):

- **Jitter buffer.** It starts only with three logical frames (1.2 s) in hand, so a packet which
  comes a little late does not leave a hole.
- **Rate lock.** A thread reads the socket every millisecond and timestamps each packet as it
  arrives; when the MLC encoder takes a frame, the time since its arrival (the latency, plus the
  resampled output not sent yet) is measured. At the start that latency is only measured, until the
  buffers after the transmitter are full and it has stopped moving (less than 4 ms in 10 s, after
  20 s at the earliest and 60 s at the latest); the value then is the target. From then on a slow
  PI loop (critically damped, time constant about 4.4 minutes) holds it by resampling the output by
  1 + offset, the offset limited to ±2000 ppm and moving at most 5 ppm per frame. The transmitter
  then follows the clock of the content server; a receiver sees a constant, small sample rate
  offset. A file given to `--mdiin` is not real time: no rate lock then.
  The target is at least 200 ms: near zero the frames are used the moment they arrive, and a fast
  radio clock would drain the queue after the transmitter without the latency showing it.
- **Pacing on stdin.** A sound card paces the transmitter by itself (the write blocks). A program which
  reads the samples from stdout (radiod) writes its input on stdin at the rate of its own sample
  clock: with `-I -` the transmitter reads as many samples from stdin as it writes, which keeps it on
  that clock, as the audio input does in the normal mode.
  radiod writes the input from the moment it starts Dream and keeps what is not read (the pipe and
  an 8 s ring), and it reads Dream's output into a 4 s ring without pushing back. So what piled up
  on stdin while the transmitter waited for the content server would let it run ahead by that
  much, out of the jitter buffer into radiod's ring. That input is thrown away before the first
  block (stderr: "MDI output: dropped N ms of input which waited on stdin"; not on Windows).
  Without this, on the bench on 2026-12-01, the jitter buffer was gone in the first seconds
  (latency 11 ms), the first version took a target of 233 ms after a fixed 10 s, swung up to
  +1460 ppm to rebuild it and took most of a 30 minute over to settle (no frame was lost); and
  with the target taken where the latency really settled, the loop would have been blind.
  With the input thrown away (1771 ms on the bench), the target was 1258 ms, taken 30 s after the
  start; the rate rose smoothly to a peak of +346 ppm at about 10 minutes and ended at +325 ppm,
  the latency stayed between 1228 and 1248 ms, and in the 15 minutes no frame was lost, there was
  no underrun, and radiod sent no silence after its 0.8 ms at the start.
- Underrun (no frame for a second): a frame with an empty MSC and the last FAC, logged.
- `dlfc` gaps larger than 1 are logged as lost frames.

The console transmitter prints a status line every 10 s, for example:

    MDI mode B, 10 kHz, service "Service 1": 1550 frames, 0 lost, 0 duplicate, 0 bad, 0 underruns,
    3 packets waiting, 0 frames queued, latency 1239 ms (target 1258), rate +338.2 ppm

The rate is the correction applied: +338 ppm means the output sample clock is that much fast.
While the start settles the target is followed by ", settling" and the rate is 0.

## Interface

- `dream -t --mdiin <addr>`: the address is whatever `CUpstreamDI::SetOrigin` accepts (file, or
  `udp://[group@]ip:port`, tcp). Also read from `Dream.ini` (`[command] mdiin`).
- Two front ends, same engine: console (`dream -t --mdiin <addr>`, no Qt window, status lines on
  stderr, Ctrl-C to stop) and, in the Qt TX program, a simple dialog for MDI mode: the MDI address,
  Start/Stop, the output device, and read-only status (received frames, lost frames, underruns,
  robustness mode, bandwidth, service labels, output level bar).
- `--mdiout` (content server mode) stays unimplemented: that is mdigen's job.

## Code plan (Dream)

1. `src/MDI/MDISource.{h,cpp}`: `CMDISource` (new, small): owns a `CUpstreamDI`-like source and
   `CTagPacketDecoderMDI`, with `ReadFrame()` returning FAC bits, SDC bits and stream bytes, plus the
   queue and the underrun handling above. Reuses the `dlfc` check from `CDecodeRSIMDI`.
2. `CDRMTransmitter`: a `bMDIInput` mode. `Init()` waits for and applies the first frame's parameters;
   `process()` runs the MDI branch of the chain.
3. `Settings.cpp`: `--mdiin` stores the address (no more error text); `main` runs the console loop.
4. Docs: `docs/TRANSMIT-AAC.md`, add the MDI mode.

## Test plan

- No hardware: `mditestgenerator` (wscs, built without ALSA/fdk, test audio from files) writes MDI to a
  pcap/mdi file, or to UDP on localhost. `dream -t --mdiin dump.mdi` writes I/Q to a file or null sink.
- Decode check: feed that I/Q to Dream's receiver (`-f`) and compare label, services and audio with
  what the generator was configured with. Also compare against `dream --rsiin` on the same MDI file
  (the receiver already decodes it directly, so FAC/SDC content can be cross-checked).
- Underrun/overrun: stop and restart the generator, pause it, send duplicate packets, shuffle packets.
- Channel changes: mode A to B, bandwidth changes, mid-stream.

## wscs side: xHE-AAC (and HE-AAC) in the content server

Findings from reading `wscs` on 2026-11-30:

- It had never been compiled with a current toolchain. Fixed and pushed to `main` (`<cstdint>`,
  `SOCKET` typedef, guarded `INVALID_SOCKET`); `mdigen` now builds and starts.
- `mdigen/FDKAudioSCE.cpp` is a stub: all encoder calls are commented out and `ReConfigure()`
  returns early (`if (ErrorStatus == 0) { can't open encoder }` always triggers). The live audio
  input path is therefore not functional today. `CTAudioFileSCE`/`CTAudioMemSCE` use a prebuilt
  audio-in-memory path (8710 lines of generated data), not live encoding.
- `sdixml` only knows `audio_coding` AAC, CELP and HVXC (`ServiceComponent.h`), and `SdcElement::Type9`
  writes the plain audio entity. xHE-AAC (and Opus) need: the extra `audio_coding` value, the xHE
  variant of SDC data entity type 9 (as in Dream's `CSDCReceive::DataEntityType9`/transmit side), and
  the XML schema/config keys for them.
- The audio superframe must be built the DRM way (fdk-aac DRM transport of our vendored fork: the
  encoder part used by `src/sourcedecoders/fdk_aac_enc_codec.cpp` in Dream). Mono xHE-AAC from 4 kbit/s,
  stereo (parametric) from 10 kbit/s, needs the 16-QAM SDC on narrow channels and mode D.

Plan for wscs:
1. Rewrite `FDKAudioSCE` for real: encoder from the fork (AAC, HE-AAC, HE-AAC v2, xHE-AAC), audio
   source from ALSA/file/stdin, sized per frame from `bytes_per_frame` of the service component.
2. Extend `sdixml` and `sdc` for xHE-AAC.
3. Keep a no-hardware config for tests (audio from a file).
4. End to end test: mdigen -> dream `--mdiin` -> I/Q -> Dream RX, for AAC, HE-AAC, xHE-AAC mono and
   stereo, modes A to D, and at the lowest bit rates we support in Dream's own transmitter.

## Order of work

1. wscs: FDKAudioSCE with AAC first (smallest change), test with `mdigen` -> `dream --rsiin` (existing path).
2. Dream: `CMDISource` + `--mdiin` + loopback test with that AAC stream.
3. wscs: xHE-AAC / HE-AAC (sdixml, SDC type 9, encoder settings), repeat the tests.
4. Slideshow/MOT and a second service in the multiplex, listen to it on the Dream RX.

## Open questions

- Does the Dream receiver already handle every tag we need from `mdigen` (ptyp, tlsi, sdci?), or does
  mdigen send tags that Dream's decoder rejects? To be checked with the first test file.
- TCP versus UDP versus file: UDP multicast first, file for tests.
- Which of Dream's command-line modes should run without Qt: check `main` for the `-t` console path.
