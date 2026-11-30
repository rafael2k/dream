/******************************************************************************\
 * Dream, MDI input for the transmitter ("modulator mode", --mdiin).
 *
 * Reads the MDI of a content server (DCP: AF and PFT packets over UDP, TCP or from a
 * file) and hands the FAC, SDC and MSC streams of every 400 ms logical frame to the
 * transmitter, which does the channel coding and the OFDM modulation. See
 * docs/MDI-INPUT-DESIGN.md.
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
\******************************************************************************/

#ifndef MDI_SOURCE_H_INCLUDED
#define MDI_SOURCE_H_INCLUDED

#include "../GlobalDefinitions.h"
#include "../util/Vector.h"
#include "../util/Modul.h"
#include "../Parameter.h"
#include "MDIInBuffer.h"
#include "PacketInOut.h"
#include "Pft.h"
#include "TagPacketDecoderMDI.h"
#include <string>
#include <vector>
#include <deque>

class CMDISource : public CPacketSink
{
public:
    CMDISource();
    virtual ~CMDISource();

    /* origin: file, or [[interface:]group:]port for UDP, "-" for TCP, see CPacketSocketNative */
    bool Open(const std::string& strOrigin);
    void Close();
    bool IsOpen() const { return source != nullptr; }
    const std::string& Origin() const { return strOrigin; }

    /* Wait (up to about a second) for the next new logical frame. False when nothing came. */
    bool NextFrame();

    /* the frame read by NextFrame() */
    bool HasFAC() const { return bHasFAC; }
    bool HasSDC() const { return bHasSDC; }
    bool HasRobMode() const { return bHasRobMode; }
    ERobMode RobMode() const { return eRobMode; }
    uint32_t FrameCount() const { return iDlfc; }
    /* FAC: 72 bits, SDC: the bits of the SDC block (including the AFS index and the CRC) */
    CVector<_BINARY>& FAC() { return vecbiFAC; }
    CVector<_BINARY>& SDC() { return vecbiSDC; }
    /* the bits of the stream (part A, then part B) as sent by the content server */
    CVector<_BINARY>& Stream(int i) { return vecbiStream[i]; }
    int NumStreamBits(int i) const { return iStreamBits[i]; }
    CTagPacketDecoderMDI& Decoder() { return TagPacketDecoder; }

    /* statistics */
    unsigned long Frames() const { return ulFrames; }
    unsigned long Lost() const { return ulLost; }
    unsigned long Duplicates() const { return ulDuplicates; }
    unsigned long Errors() const { return ulErrors; }
    unsigned long Timeouts() const { return ulTimeouts; }

    /* CPacketSink */
    virtual void SendPacket(const std::vector<_BYTE>& vecbydata, uint32_t addr = 0, uint16_t port = 0);
    virtual bool SetDestination(const std::string&) { return false; }
    virtual bool GetDestination(std::string&) { return false; }

private:
    std::string strOrigin;
    CPacketSource* source;
    CPft Pft;
    CMDIInBuffer queue;
    CTagPacketDecoderMDI TagPacketDecoder;
    CParameter DummyParam; /* the RSCI tag decoders want a parameter object to write to */

    bool bHasFAC, bHasSDC, bHasRobMode;
    ERobMode eRobMode;
    uint32_t iDlfc;
    bool bHaveLast;
    uint32_t iLastDlfc;
    CVector<_BINARY> vecbiFAC;
    CVector<_BINARY> vecbiSDC;
    CVector<_BINARY> vecbiStream[MAX_NUM_STREAMS];
    int iStreamBits[MAX_NUM_STREAMS];

    unsigned long ulFrames, ulLost, ulDuplicates, ulErrors, ulTimeouts;
};

/* The three sources of the transmit chain which are replaced in MDI mode. They are output
   driven like the generators they replace: the cell mapping asks for the FAC of a frame,
   the MLC encoder for the MSC of a frame and, once per super frame, for the SDC. */
class CMDIFeeder
{
public:
    CMDIFeeder() : pSource(nullptr), queue(), iBase(0), iPosFAC(0), iPosMSC(0), iPosSDC(0),
        bHaveFAC(false), iFramesSent(0), iUnderruns(0) {}
    void SetSource(CMDISource* p) { pSource = p; }
    CMDISource* Source() { return pSource; }

    /* Wait for the frame to start with (the first of a super frame, which carries the SDC) */
    bool Prepare();
    void Rewind() { queue.clear(); iBase = iPosFAC = iPosMSC = iPosSDC = 0; bHaveFAC = false; }

    void GetFAC(CVector<_BINARY>& vecbiOut);
    void GetSDC(CVector<_BINARY>& vecbiOut, int iNumBits);
    /* all streams in the order of the MSC: part A of every stream, then part B of every stream */
    void GetMSC(CVector<_BINARY>& vecbiOut, CParameter& Parameters);

    unsigned long FramesSent() const { return iFramesSent; }
    unsigned long Underruns() const { return iUnderruns; }

private:
    /* a logical frame (400 ms) of the content server. The FAC, the SDC and the MSC are asked
       for by different modules, which are not at the same frame at the same moment (the
       interleaver asks for the MSC ahead of the FAC), so every one has its own position */
    struct Frame {
        bool bHasFAC, bHasSDC;
        CVector<_BINARY> vecbiFAC, vecbiSDC;
        CVector<_BINARY> vecbiStream[MAX_NUM_STREAMS];
        int iStreamBits[MAX_NUM_STREAMS];
    };
    bool Fetch();
    Frame& Get(size_t iIndex);
    void Trim();

    CMDISource* pSource;
    std::deque<Frame> queue;
    size_t iBase;      /* the number of the first frame in the queue */
    size_t iPosFAC, iPosMSC, iPosSDC;
    bool bHaveFAC;
    unsigned long iFramesSent, iUnderruns;
    CVector<_BINARY> vecbiLastFAC;
};

class CMDIFACSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDIFACSource() : pFeeder(nullptr) {}
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter&) { iOutputBlockSize = NUM_FAC_BITS_PER_BLOCK; }
    virtual void ProcessDataInternal(CParameter&) { pFeeder->GetFAC(*pvecOutputData); }
    CMDIFeeder* pFeeder;
};

class CMDISDCSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDISDCSource() : pFeeder(nullptr) {}
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter& P) { iOutputBlockSize = P.iNumSDCBitsPerSFrame; }
    virtual void ProcessDataInternal(CParameter&) { pFeeder->GetSDC(*pvecOutputData, iOutputBlockSize); }
    CMDIFeeder* pFeeder;
};

class CMDIMSCSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDIMSCSource() : pFeeder(nullptr), iBits(0) {}
    /* the size of a frame of the MSC in bits, as the MLC encoder wants it (not always a whole
       number of bytes: the last bits are zero) */
    void SetBits(int i) { iBits = i; }
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter& P);
    virtual void ProcessDataInternal(CParameter& P) { pFeeder->GetMSC(*pvecOutputData, P); }
    CMDIFeeder* pFeeder;
    int iBits;
};

#endif
