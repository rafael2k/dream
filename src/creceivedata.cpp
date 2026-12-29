/******************************************************************************\
 * BBC and Technische Universitaet Darmstadt, Institut fuer Nachrichtentechnik
 * Copyright (c) 2001-2019
 *
 * Author(s):
 * Volker Fischer, Julian Cable
 *
 * Description:
 *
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

#include "creceivedata.h"
#include "Parameter.h"
#include "util/FileTyper.h"
#include "IQInputFilter.h"
#include "UpsampleFilter.h"
#include "matlib/MatlibSigProToolbox.h"

using namespace std;

const static int SineTable[] = { 0, 1, 0, -1, 0 };
const static _REAL PSDWindowGain = 0.39638; /* power gain of the Hamming window */

//inline _REAL sample2real(_SAMPLE s) { return _REAL(s)/32768.0; }
inline _REAL sample2real(_SAMPLE s) {
    return _REAL(s);
}

CReceiveData::CReceiveData():
    pSound(nullptr),
    veccInpData(INPUT_DATA_VECTOR_SIZE, 0.0),
    bFippedSpectrum(false), eInChanSelection(CS_MIX_CHAN), iPhase(0),spectrumAnalyser()
{}

CReceiveData::~CReceiveData()
{
}

void CReceiveData::Stop()
{
    if(pSound!=nullptr) {
        pSound->Close();
        pSound = nullptr;
    }
}

void CReceiveData::SetSoundInterface(CSoundInInterface* device)
{
    //soundDevice = device;
    if(pSound != nullptr) {
        pSound->Close();
    }
    pSound = device;
}

void CReceiveData::ProcessDataInternal(CParameter& Parameters)
{
    int i;

    /* OPH: update free-running symbol counter */
    Parameters.Lock();

    iFreeSymbolCounter++;
    if (iFreeSymbolCounter >= Parameters.CellMappingTable.iNumSymPerFrame * 2) /* x2 because iOutputBlockSize=iSymbolBlockSize/2 */
    {
        iFreeSymbolCounter = 0;
        /* calculate the PSD once per frame for the RSI output */
        if (Parameters.bMeasurePSD) {
            emitRSCIData(Parameters);
        }
    }
    Parameters.Unlock();

    /* Get data from sound interface. The read function must be a
       blocking function! */

    int iInputBufferSize = iOutputBlockSize * iDownscaleRatio / iUpscaleRatio; // samples

    bool bBad = true;
    if (pSound != nullptr)
    {
        bBad = pSound->Read(vecsSoundBuffer, Parameters);
    }

    Parameters.Lock();
    Parameters.ReceiveStatus.InterfaceI.SetStatus(bBad ? CRC_ERROR : RX_OK); /* Red light */
    Parameters.Unlock();

    if(bBad)
        return;


    {

        /* Write data to output buffer. Do not set the switch command inside
           the for-loop for efficiency reasons */
        switch (eInChanSelection)
        {
        case CS_LEFT_CHAN:
            for (i = 0; i < iInputBufferSize; i++)
	    {
                vecf_X_re[i] = sample2real(vecsSoundBuffer[2 * i]);
		vecf_X_im[i] = 0.0f;
	    }
            break;

        case CS_RIGHT_CHAN:
            for (i = 0; i < iInputBufferSize; i++)
            {
                vecf_X_re[i] = sample2real(vecsSoundBuffer[2 * i + 1]);
		vecf_X_im[i] = 0.0f;
            }
            break;

        case CS_MIX_CHAN:
            for (i = 0; i < iInputBufferSize; i++)
            {
                /* Mix left and right channel together */
                vecf_X_re[i] = _REAL(sample2real(vecsSoundBuffer[2 * i]) + sample2real(vecsSoundBuffer[2 * i + 1])) / 2.0;
		vecf_X_im[i] = 0.0f;
            }
            break;

        case CS_SUB_CHAN:
            for (i = 0; i < iInputBufferSize; i++)
            {
                /* Subtract right channel from left */
                vecf_X_re[i] = _REAL(sample2real(vecsSoundBuffer[2 * i]) - sample2real(vecsSoundBuffer[2 * i + 1])) / 2.0;
		vecf_X_im[i] = 0.0f;
            }
            break;

        /* I / Q input */
        case CS_IQ_POS:
            for (i = 0; i < iInputBufferSize; i++)
            {
		vecf_X_re[i] = _REAL(sample2real(vecsSoundBuffer[2 * i]));
		vecf_X_im[i] = _REAL(sample2real(vecsSoundBuffer[2 * i + 1]));
            }
            break;

        case CS_IQ_NEG:
            for (i = 0; i < iInputBufferSize; i++)
            {
		vecf_X_re[i] = _REAL(sample2real(vecsSoundBuffer[2 * i + 1]));
		vecf_X_im[i] = _REAL(sample2real(vecsSoundBuffer[2 * i]));
            }
            break;

        case CS_IQ_POS_ZERO:
            for (i = 0; i < iInputBufferSize; i++)
            {
                /* Shift signal to vitual intermediate frequency before applying
                   the Hilbert filtering */
                _COMPLEX cCurSig = _COMPLEX(_REAL(sample2real(vecsSoundBuffer[2 * i])), _REAL(sample2real(vecsSoundBuffer[2 * i + 1])));

                cCurSig *= cCurExp;

                /* Rotate exp-pointer on step further by complex multiplication
                   with precalculated rotation vector cExpStep */
                cCurExp *= cExpStep;

		vecf_X_re[i] = real(cCurSig);
		vecf_X_im[i] = imag(cCurSig);
            }
            break;

        case CS_IQ_NEG_ZERO:
            for (i = 0; i < iInputBufferSize; i++)
            {
                /* Shift signal to vitual intermediate frequency before applying
                   the Hilbert filtering */
                _COMPLEX cCurSig = _COMPLEX(_REAL(sample2real(vecsSoundBuffer[2 * i + 1])), _REAL(sample2real(vecsSoundBuffer[2 * i])));

                cCurSig *= cCurExp;

                /* Rotate exp-pointer on step further by complex multiplication
                   with precalculated rotation vector cExpStep */
                cCurExp *= cExpStep;

		vecf_X_re[i] = real(cCurSig);
		vecf_X_im[i] = imag(cCurSig);
            }
            break;

        case CS_IQ_POS_SPLIT: // These take Re{s(t) exp j pi/2 t} which converts a complex baseband signal to a real low-IF signal centred on f_s/4. Apparently for use with the 1:2 upsampler
            for (i = 0; i < iInputBufferSize; i += 4)
            {
                vecf_X_re[i + 0] =  _REAL(sample2real(vecsSoundBuffer[2 * i]));
		vecf_X_im[i + 0] = 0.0f;
                vecf_X_re[i + 1] = _REAL(sample2real(-vecsSoundBuffer[2 * i + 3]));
		vecf_X_im[i + 1] = 0.0f;
                vecf_X_re[i + 2] = _REAL(sample2real(-vecsSoundBuffer[2 * i + 4]));
		vecf_X_im[i + 2] = 0.0f;
                vecf_X_re[i + 3] =  _REAL(sample2real(vecsSoundBuffer[2 * i + 7]));
		vecf_X_im[i + 3] = 0.0f;
            }
            break;

        case CS_IQ_NEG_SPLIT:
            for (i = 0; i < iInputBufferSize; i += 4)
            {
                vecf_X_re[i + 0] =  _REAL(sample2real(vecsSoundBuffer[2 * i + 1]));
		vecf_X_im[i + 0] = 0.0f;
                vecf_X_re[i + 1] = _REAL(sample2real(-vecsSoundBuffer[2 * i + 2]));
		vecf_X_im[i + 1] = 0.0f;
                vecf_X_re[i + 2] = _REAL(sample2real(-vecsSoundBuffer[2 * i + 5]));
		vecf_X_im[i + 2] = 0.0f;
                vecf_X_re[i + 3] =  _REAL(sample2real(vecsSoundBuffer[2 * i + 6]));
		vecf_X_im[i + 3] = 0.0f;
            }
            break;
        }
    }

    /* Copy data in buffer for spectrum calculation */
    CVector<_COMPLEX> veccData(iInputBufferSize);
    for (int i=0; i<iInputBufferSize; i++)
      veccData[i] = _COMPLEX(vecf_X_re[i], vecf_X_im[i]);
    mutexInpData.Lock();
    veccInpData.AddEnd(veccData, iInputBufferSize);
    mutexInpData.Unlock();

    // Up/down-scaling if applicable
    upDownSample_L.ProcessData(1, &vecf_X_re[0], &vecf_Y_re[0]);
    upDownSample_R.ProcessData(1, &vecf_X_im[0], &vecf_Y_im[0]);

    for (int i=0; i<iOutputBlockSize; i++)
      (*pvecOutputData)[i] = _COMPLEX(vecf_Y_re[i], vecf_Y_im[i]);

    /* Flip spectrum if necessary ------------------------------------------- */
// TODO: this only works for real signals.
    if (bFippedSpectrum)
    {
        /* Since iOutputBlockSize is always even we can do some opt. here */
        for (i = 0; i < iOutputBlockSize; i+=2)
        {
            /* We flip the spectrum by using the mirror spectrum at the negative
               frequencys. If we shift by half of the sample frequency, we can
               do the shift without the need of a Hilbert transformation */
            (*pvecOutputData)[i] = -(*pvecOutputData)[i];
        }
    }

    /* Update level meter */
    SignalLevelMeter.Update((*pvecOutputData));
    Parameters.Lock();
    Parameters.SetIFSignalLevel(SignalLevelMeter.Level());
    Parameters.Unlock();

}

void CReceiveData::InitInternal(CParameter& Parameters)
{
    /* Init sound interface. Set it to one symbol. The sound card interface
           has to taken care about the buffering data of a whole MSC block.
           Use stereo input (* 2) */

    if (pSound == nullptr)
        return;

    Parameters.Lock();
    Parameters.FetchNewSampleRate();
    /* We define iOutputBlockSize as half the iSymbolBlockSize because
       if a positive frequency offset is present in drm signal,
       after some time a buffer overflow occur in the output buffer of
       InputResample.ProcessData() */
    /* Define output block-size */
    iOutputBlockSize = Parameters.CellMappingTable.iSymbolBlockSize / 2;
    iMaxOutputBlockSize = iOutputBlockSize * 2;
    /* Get signal sample rate */
    iSampleRate = Parameters.GetSigSampleRate();
    iUpscaleRatio = Parameters.GetSigUpscaleRatio();
    iDownscaleRatio = Parameters.GetSigDownscaleRatio();
    Parameters.Unlock();

    /* the spectrum and PSD plots need the real signal rate (96 kHz with a 192 kHz sound card or
       SDR, not the 48 kHz default), otherwise their frequency scale is wrong */
    spectrumAnalyser.SetSampleRate(iSampleRate);

    const int iOutputBlockAlignment = iOutputBlockSize & 3;
    if (iOutputBlockAlignment) {
        fprintf(stderr, "CReceiveData::InitInternal(): iOutputBlockAlignment = %i\n", iOutputBlockAlignment);
    }

    spectrumAnalyser.SetSampleRate(iSampleRate * iDownscaleRatio / iUpscaleRatio);

    try {


        bool bChanged = false;
        int iInputBufferSize = iOutputBlockSize * iDownscaleRatio / iUpscaleRatio; // samples

        bChanged = (pSound==nullptr)?true:pSound->Init(iSampleRate * iDownscaleRatio / iUpscaleRatio, iInputBufferSize * 2, true);
        /* Clear input data buffer on change samplerate change */
        if (bChanged)
        {
            ClearInputData();
            int iNewInputDataVectorSize = iSampleRate / 48000 * INPUT_DATA_VECTOR_SIZE * iDownscaleRatio / iUpscaleRatio;
            fprintf(stderr, "reinitialising veccInpData to size %d\n", iNewInputDataVectorSize);
	    veccInpData.Init(iNewInputDataVectorSize,0.0);
        }

        /* Init 2X up/downscaler */
	upDownSample_L.Init(iOutputBlockSize, iUpscaleRatio, iDownscaleRatio);
	upDownSample_R.Init(iOutputBlockSize, iUpscaleRatio, iDownscaleRatio);

        vecf_X_re.resize(unsigned(iInputBufferSize));
        vecf_X_im.resize(unsigned(iInputBufferSize));

        vecf_Y_re.resize(unsigned(iOutputBlockSize));
        vecf_Y_im.resize(unsigned(iOutputBlockSize));

        /* Init buffer size for taking stereo input */
        vecsSoundBuffer.Init(iOutputBlockSize * 2 * iDownscaleRatio / iUpscaleRatio);

        /* Init signal meter */
        SignalLevelMeter.Init(0);

        /* Inits for I / Q input, only if it is not already
           to keep the history intact */
        if (vecrReHist.Size() != NUM_TAPS_IQ_INPUT_FILT || bChanged)
        {
            vecrReHist.Init(NUM_TAPS_IQ_INPUT_FILT, 0.0);
            vecrImHist.Init(NUM_TAPS_IQ_INPUT_FILT, 0.0);
        }

        /* Start with phase null (can be arbitrarily chosen) */
        cCurExp = 1.0;

        /* Set rotation vector to mix signal from zero frequency to virtual
           intermediate frequency */
        const _REAL rNormCurFreqOffsetIQ = 2.0 * crPi * VIRTUAL_INTERMED_FREQ / _REAL(iSampleRate);

        cExpStep = _COMPLEX(cos(rNormCurFreqOffsetIQ), sin(rNormCurFreqOffsetIQ));


        /* OPH: init free-running symbol counter */
        iFreeSymbolCounter = 0;

    }
    catch (CGenErr GenErr)
    {
        pSound = nullptr;
    }
    catch (string strError)
    {
        pSound = nullptr;
    }
}

_REAL CReceiveData::HilbertFilt(const _REAL rRe, const _REAL rIm)
{
    /*
        Hilbert filter for I / Q input data. This code is based on code written
        by Cesco (HB9TLK)
    */

    /* Move old data */
    for (int i = 0; i < NUM_TAPS_IQ_INPUT_FILT - 1; i++)
    {
        vecrReHist[i] = vecrReHist[i + 1];
        vecrImHist[i] = vecrImHist[i + 1];
    }

    vecrReHist[NUM_TAPS_IQ_INPUT_FILT - 1] = rRe;
    vecrImHist[NUM_TAPS_IQ_INPUT_FILT - 1] = rIm;

    /* Filter */
    _REAL rSum = 0.0;
    for (unsigned i = 1; i < NUM_TAPS_IQ_INPUT_FILT; i += 2)
        rSum += _REAL(fHilFiltIQ[i]) * vecrImHist[int(i)];

    return (rSum + vecrReHist[IQ_INP_HIL_FILT_DELAY]) / 2;
}

/*
    Convert Real to I/Q frequency when bInvert is false
    Convert I/Q to Real frequency when bInvert is true
*/
_REAL CReceiveData::ConvertFrequency(_REAL rFrequency, bool bInvert) const
{
    const int iInvert = bInvert ? -1 : 1;

    if (eInChanSelection == CS_IQ_POS_SPLIT ||
            eInChanSelection == CS_IQ_NEG_SPLIT)
        rFrequency -= iSampleRate / 4 * iInvert;
    else if (eInChanSelection == CS_IQ_POS_ZERO ||
             eInChanSelection == CS_IQ_NEG_ZERO)
        rFrequency -= VIRTUAL_INTERMED_FREQ * iInvert;

    return rFrequency;
}

void CReceiveData::GetInputSpec(CVector<_REAL>& vecrData, CVector<_REAL>& vecrScale)
{
    spectrumAnalyser.setNegativeFrequency(eInChanSelection == CS_IQ_POS_SPLIT || eInChanSelection == CS_IQ_NEG_SPLIT || eInChanSelection == CS_IQ_POS_ZERO || eInChanSelection == CS_IQ_NEG_ZERO || eInChanSelection == CS_IQ_POS || eInChanSelection == CS_IQ_NEG);
    spectrumAnalyser.setOffsetFrequency((eInChanSelection == CS_IQ_POS_ZERO) || (eInChanSelection == CS_IQ_NEG_ZERO));
    mutexInpData.Lock();
    spectrumAnalyser.CalculateSpectrum(veccInpData, NUM_SMPLS_4_INPUT_SPECTRUM);
    mutexInpData.Unlock();
    /* The calibration factor of 18.49 was determined experimentaly,
       give 0 dB for a full scale sine wave input (0 dBFS) */

    const _REAL rNormData = pow(_REAL(_MAXSHORT) * _REAL(NUM_SMPLS_4_INPUT_SPECTRUM),2) / 18.49;
    spectrumAnalyser.PSD2LogPSD(rNormData, vecrData, vecrScale);
}

void CReceiveData::GetInputPSD(CVector<_REAL>& vecrData, CVector<_REAL>& vecrScale,
                 const int iLenPSDAvEachBlock,
                 const int iNumAvBlocksPSD,
                 const int iPSDOverlap)
{
    spectrumAnalyser.setNegativeFrequency(eInChanSelection == CS_IQ_POS_SPLIT || eInChanSelection == CS_IQ_NEG_SPLIT || eInChanSelection == CS_IQ_POS_ZERO || eInChanSelection == CS_IQ_NEG_ZERO || eInChanSelection == CS_IQ_POS || eInChanSelection == CS_IQ_NEG);
    spectrumAnalyser.setOffsetFrequency((eInChanSelection == CS_IQ_POS_ZERO) || (eInChanSelection == CS_IQ_NEG_ZERO));
    mutexInpData.Lock();
    spectrumAnalyser.CalculateLinearPSD(veccInpData, iLenPSDAvEachBlock, iNumAvBlocksPSD, iPSDOverlap);
    mutexInpData.Unlock();

    const _REAL rNormData =  pow(_REAL(_MAXSHORT) * _REAL(iLenPSDAvEachBlock), 2) * _REAL(iNumAvBlocksPSD) * PSDWindowGain;

    spectrumAnalyser.PSD2LogPSD(rNormData, vecrData, vecrScale);
}

void CReceiveData::emitRSCIData(CParameter& Parameters)
{
    /* Init the constants for scale and normalization */
    bool bNegativeFrequency = (eInChanSelection == CS_IQ_POS_SPLIT || eInChanSelection == CS_IQ_NEG_SPLIT || eInChanSelection == CS_IQ_POS_ZERO || eInChanSelection == CS_IQ_NEG_ZERO || eInChanSelection == CS_IQ_POS || eInChanSelection == CS_IQ_NEG);
    int iInputSampleRate = iSampleRate * iDownscaleRatio / iUpscaleRatio; // TODO have two variables throughout; input and output sample rate
    int N = iInputSampleRate / 48000 * LEN_PSD_AV_EACH_BLOCK_RSI; // Constant is scaled for 48kHz sampling // TODO define as 187.5Hz resolution instead
    spectrumAnalyser.setNegativeFrequency(bNegativeFrequency);
    spectrumAnalyser.setOffsetFrequency((eInChanSelection == CS_IQ_POS_ZERO) || (eInChanSelection == CS_IQ_NEG_ZERO));
    mutexInpData.Lock();
    spectrumAnalyser.CalculateLinearPSD(veccInpData, N, NUM_AV_BLOCKS_PSD_RSI, iInputSampleRate / 48000 * PSD_OVERLAP_RSI);
    mutexInpData.Unlock();


    const _REAL rNormData =  pow(_REAL(_MAXSHORT) * _REAL(N), 2) * _REAL(NUM_AV_BLOCKS_PSD_RSI) * PSDWindowGain;

    CVector<_REAL>		vecrData;
    CVector<_REAL>		vecrScale;
    spectrumAnalyser.PSD2LogPSD(rNormData, vecrData, vecrScale);

    /* Data required for rpsd tag */
    /* extract the values from -8kHz to +8kHz/18kHz relative to 12kHz, i.e. 4kHz to 20kHz */
    /*const int startBin = 4000.0 * LEN_PSD_AV_EACH_BLOCK_RSI /iSampleRate;
    const int endBin = 20000.0 * LEN_PSD_AV_EACH_BLOCK_RSI /iSampleRate;*/
    /* The above calculation doesn't round in the way FhG expect. Probably better to specify directly */

    /* For 20k mode, we need -8/+18, which is more than the Nyquist rate of 24kHz. */
    /* Assume nominal freq = 7kHz (i.e. 2k to 22k) and pad with zeroes (roughly 1kHz each side) */

    int iStartBin = 22;
    int iEndBin = 106;
    int iVecSize = iEndBin - iStartBin + 1; //85

    //_REAL rIFCentreFrequency = Parameters.FrontEndParameters.rIFCentreFreq;

    ESpecOcc eSpecOcc = Parameters.GetSpectrumOccup();
    if (eSpecOcc == SO_4 || eSpecOcc == SO_5)
    {
        iStartBin = 0;
        iEndBin = 127;
        iVecSize = 139;
    }
    /* Line up the the middle of the vector with the quarter-Nyquist bin of FFT */
    int iStartIndex = iStartBin - (LEN_PSD_AV_EACH_BLOCK_RSI/4) + (iVecSize-1)/2;


    /* use positive frequencies if negative ones are present */
    if (bNegativeFrequency)
    {
        iStartBin += N/2;
        iEndBin += N/2;
    }

    /* Fill with zeros to start with */
    Parameters.vecrPSD.Init(iVecSize, 0.0);

    for (int i=iStartIndex, j=iStartBin; j<=iEndBin; i++,j++)
        Parameters.vecrPSD[i] = vecrData[j];

    // Wide spectrum tag 
    /* Fill with zeros to start with */
    Parameters.vecrPSDWide.Init(N, 0.0);

    for (int i=0; i<N; i++)
        Parameters.vecrPSDWide[i] = vecrData[i];

    Parameters.iPSDWideStartFrequency = -Parameters.FrontEndParameters.rIFCentreFreq - (bNegativeFrequency ? N/2 : 0) * 187.5;
    Parameters.iPSDWideEndFrequency = Parameters.iPSDWideStartFrequency + 187.5 * (N-1);

    spectrumAnalyser.CalculateSigStrengthCorrection(Parameters, vecrData);

    spectrumAnalyser.CalculatePSDInterferenceTag(Parameters, vecrData);
}


