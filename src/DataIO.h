/******************************************************************************\
 * Technische Universitaet Darmstadt, Institut fuer Nachrichtentechnik
 * Copyright (c) 2001-2005
 *
 * Author(s):
 * Volker Fischer, Andrew Murphy
 *
 * Description:
 * See Data.cpp
 *
 * 11/21/2005 Andrew Murphy, BBC Research & Development, 2005
 * - Addition GetSDCReceive(), Added CSplit class
 *
 ******************************************************************************
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program; if not, write to the Free Software Foundation, Inc.,
 * 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
 *
\******************************************************************************/

#if !defined(DATA_H__3B0BA660_CA63_4344_BB2B_23E7A0D31912__INCLUDED_)
#define DATA_H__3B0BA660_CA63_4344_BB2B_23E7A0D31912__INCLUDED_

#include "sound/soundinterface.h"
#ifdef HAVE_SDR_TX
#include "sound/TxAudioCapture.h"
#endif
#include "Parameter.h"
#include "util/Modul.h"
#include "FAC/FAC.h"
#include "SDC/SDC.h"
#include "TextMessage.h"
#include "util/AudioFile.h"
#include "util/Utilities.h"
#include "AMDemodulation.h" // For CMixer

/* Definitions ****************************************************************/

/* In case of random-noise, define number of blocks */
#define DEFAULT_NUM_SIM_BLOCKS 50

/* Time span used for averaging the audio spectrum. Shall be higher than the
   400 ms DRM audio block */
#define TIME_AV_AUDIO_SPECT_MS 500 /* ms */

/* Normalization constant for two mixed signals. If this constant is 0.5, no
   overrun of the "short" variable can happen but uncorrelated channels would have quite much lower
   power (-3dB). In case of uncorrelated channels the constant sqrt(2)/2 could be used. We choose the not to clip scenario. */
#define MIX_OUT_CHAN_NORM_CONST (0.5f)


/* Classes ********************************************************************/
/* MSC ---------------------------------------------------------------------- */
class CReadData : public CTransmitterModul<_SAMPLE, _SAMPLE>
{
public:
    CReadData() : pSound(nullptr) {}
    virtual ~CReadData() {}

    _REAL GetLevelMeter() {
        return SignalLevelMeter.Level();
    }
    /* level of the left and of the right channel */
    _REAL GetLevelMeterLeft() {
        return SignalLevelMeterL.Level();
    }
    _REAL GetLevelMeterRight() {
        return SignalLevelMeterR.Level();
    }
    void SetSoundInterface(CSoundInInterface* device) { pSound = device; }
    void Stop();
#ifdef HAVE_SDR_TX
    void SetAudioClock(std::shared_ptr<SoapyTxLevels> status) {
        capture.reset();
        levels = status;
    }
#endif
    bool InputEnded() { return pSound != nullptr && pSound->IsEof(); }
    std::string GetSoundInterfaceVersion() {
        return pSound->GetVersion();
    }

protected:
    CSoundInInterface*  pSound;
#ifdef HAVE_SDR_TX
    std::shared_ptr<SoapyTxLevels> levels;
    std::unique_ptr<CTxAudioCapture> capture;
#endif
    CVector<_SAMPLE> vecsSoundBuffer;
    CSignalLevelMeter SignalLevelMeter;
    CSignalLevelMeter SignalLevelMeterL, SignalLevelMeterR;
    int iSampleRate;

    virtual void InitInternal(CParameter& TransmParam);
    virtual void ProcessDataInternal(CParameter& TransmParam);
};

class CWriteData : public CReceiverModul<_SAMPLE, _SAMPLE>
{
public:
    CWriteData();
    virtual ~CWriteData() {}

    void StartWriteWaveFile(const std::string& strFileName);
    bool GetIsWriteWaveFile() {
        return bDoWriteWaveFile;
    }
    void StopWriteWaveFile();

    void MuteAudio(bool bNewMA) {
        bMuteAudio = bNewMA;
    }
    /* output volume: 0 dB (unchanged) up to +24 dB, the samples are clipped */
    void SetAudioGainDb(int iDb) {
        if (iDb < 0) iDb = 0;
        if (iDb > 24) iDb = 24;
        rAudioGain = _REAL(pow(10.0, iDb / 20.0));
        iAudioGainDb = iDb;
    }
    int GetAudioGainDb() {
        return iAudioGainDb;
    }
    bool GetMuteAudio() {
        return bMuteAudio;
    }

    void SetSoundBlocking(const bool bNewBl)
    {
        bNewSoundBlocking = bNewBl;
        SetInitFlag();
    }

    void GetAudioSpec(CVector<_REAL>& vecrData, CVector<_REAL>& vecrScale);

    void SetOutChanSel(const EOutChanSel eNS) {
        eOutChanSel = eNS;
    }
    EOutChanSel GetOutChanSel() {
        return eOutChanSel;
    }
    void SetSoundInterface(CSoundOutInterface* device) { pSound = device; }
    void Stop() { if (pSound != nullptr) pSound->Close(); }
    std::string GetSoundInterfaceVersion() {
        return pSound->GetVersion();
    }

protected:
    CSoundOutInterface* pSound;
    bool bMuteAudio;
    _REAL rAudioGain;
    int iAudioGainDb;
    CWaveFile WaveFileAudio;
    bool bDoWriteWaveFile;
    bool bSoundBlocking;
    bool bNewSoundBlocking;
    CVector<_SAMPLE> vecsTmpAudData;
    EOutChanSel eOutChanSel;
    _REAL rMixNormConst;

    CShiftRegister<_SAMPLE> vecsOutputData;
    CFftPlans FftPlan;
    CComplexVector veccFFTInput;
    CComplexVector veccFFTOutput;
    CRealVector vecrAudioWindowFunction;
    int iAudSampleRate;
    int                     iNumSmpls4AudioSprectrum;
    int                     iNumBlocksAvAudioSpec;
    int                     iMaxAudioFrequency;

    virtual void InitInternal(CParameter& Parameters);
    virtual void ProcessDataInternal(CParameter& Parameters);
};


/* FAC ---------------------------------------------------------------------- */
class CGenerateFACData : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CGenerateFACData() {}
    virtual ~CGenerateFACData() {}

protected:
    CFACTransmit FACTransmit;

    virtual void InitInternal(CParameter& TransmParam);
    virtual void ProcessDataInternal(CParameter& TransmParam);
};

class CUtilizeFACData : public CReceiverModul<_BINARY, _BINARY>
{
public:
    CUtilizeFACData() :
        bSyncInput(false), bCRCOk(false) {}
    virtual ~CUtilizeFACData() {}

    /* To set the module up for synchronized DRM input data stream */
    void SetSyncInput(bool bNewS) {
        bSyncInput = bNewS;
    }

    bool GetCRCOk() const {
        return bCRCOk;
    }

protected:
    CFACReceive FACReceive;
    bool bSyncInput;
    bool bCRCOk;

    virtual void InitInternal(CParameter& Parameters);
    virtual void ProcessDataInternal(CParameter& Parameters);
};


/* SDC ---------------------------------------------------------------------- */
class CGenerateSDCData : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CGenerateSDCData() {}
    virtual ~CGenerateSDCData() {}

protected:
    CSDCTransmit SDCTransmit;

    virtual void InitInternal(CParameter& TransmParam);
    virtual void ProcessDataInternal(CParameter& TransmParam);
};

class CUtilizeSDCData : public CReceiverModul<_BINARY, _BINARY>
{
public:
    CUtilizeSDCData() {}
    virtual ~CUtilizeSDCData() {}

    CSDCReceive* GetSDCReceive() {
        return &SDCReceive;
    }

protected:
    CSDCReceive SDCReceive;
    bool bFirstBlock;

    virtual void InitInternal(CParameter& Parameters);
    virtual void ProcessDataInternal(CParameter& Parameters);
};


/******************************************************************************\
* Data type conversion classes needed for simulation and AMSS decoding         *
\******************************************************************************/
/* Conversion from channel output to resample module input */
class CDataConvChanResam : public CReceiverModul<CChanSimDataMod, _COMPLEX>
{
protected:
    virtual void InitInternal(CParameter& Parameters)
    {
        iInputBlockSize = Parameters.CellMappingTable.iSymbolBlockSize;
        iOutputBlockSize = Parameters.CellMappingTable.iSymbolBlockSize;
    }
    virtual void ProcessDataInternal(CParameter&)
    {
        for (int i = 0; i < iOutputBlockSize; i++)
            (*pvecOutputData)[i] = (*pvecInputData)[i].tOut;
    }
};

/* Takes an input buffer and splits it 2 ways */
class CSplit: public CReceiverModul<_COMPLEX, _COMPLEX>
{
protected:
    virtual void InitInternal(CParameter& Parameters)
    {
        iInputBlockSize = Parameters.CellMappingTable.iSymbolBlockSize;
        iOutputBlockSize = Parameters.CellMappingTable.iSymbolBlockSize;
        iOutputBlockSize2 = Parameters.CellMappingTable.iSymbolBlockSize;
    }
    virtual void ProcessDataInternal(CParameter&)
    {
        for (int i = 0; i < iInputBlockSize; i++)
        {
            (*pvecOutputData)[i] = (*pvecInputData)[i];
            (*pvecOutputData2)[i] = (*pvecInputData)[i];
        }
    }
};


class CWriteIQFile : public CReceiverModul<_COMPLEX, _REAL>
{
public:
    CWriteIQFile();
    virtual ~CWriteIQFile();

    void StartRecording(CParameter& Parameters);
    void StopRecording();

    void NewFrequency(CParameter &Parameters);

    bool IsRecording() {
        return bIsRecording;
    }

protected:
    FILE * pFile;
    CVector<_SAMPLE> vecsTmpAudData;

    virtual void InitInternal(CParameter& Parameters);
    virtual void ProcessDataInternal(CParameter& Parameters);
    void  OpenFile(CParameter& Parameters);

    /* For doing the IF to IQ conversion (stolen from AM demod) */
    CRealVector rvecInpTmp;
    CComplexVector cvecHilbert;
    int iHilFiltBlLen;
    CFftPlans FftPlansHilFilt;

    CComplexVector cvecBReal;
    CComplexVector cvecBImag;
    CRealVector rvecZReal;
    CRealVector rvecZImag;

    CMixer Mixer;

    int iFrequency; // For use in generating filename
    bool bIsRecording;
    bool bChangeReceived;

};


#endif // !defined(DATA_H__3B0BA660_CA63_4344_BB2B_23E7A0D31912__INCLUDED_)
