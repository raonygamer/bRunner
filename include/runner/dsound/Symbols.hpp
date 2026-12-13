#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

/// The entries of BLACK's DirectSound library (XDK 5849, USA default.xbe) that the title reaches.
///
/// The library sits in the DSOUND section from 0x217FC0 to 0x224EB4. Each function is named as
/// the XDK names it; all are stdcall, and the return that removes their arguments shows how
/// many they take. These are every entry the title reaches: the calls into the section from the
/// title's code and its XMV player, and the stream vtables. The C wrappers the title also calls
/// (IDirectSoundStream_SetVolume 0x21984B, _SetHeadroom 0x219850, _SetMixBinVolumes 0x219855,
/// _Pause 0x21985A, _FlushEx 0x21985F, _SetMixBins 0x21A20F) only jump or forward to the
/// methods below.
///
/// @note Each address and argument count is BLACK's, from the disassembly cited with it.
namespace runner::dsound::symbols
{
    using bjit::guest::Address;

    /// Creates the DirectSound device: HRESULT (pguidDeviceId, ppDirectSound, pUnkOuter); ret 0xC at 0x21B53A.
    ///
    /// Stores the interface, the object plus 8, through its second argument at 0x21B524.
    constexpr game::Address DirectSoundCreate{ 0x0021B4F6 };
    /// Creates a stream: HRESULT (pdssd, ppStream); ret 8.
    ///
    /// The title's one call is at 0x1488CF.
    constexpr game::Address DirectSoundCreateStream{ 0x0021B53D };
    /// Runs the library's deferred work (0x218693) under its lock: void (); ret at 0x21989F.
    ///
    /// The title calls it once a frame (0x8CB21), and its XMV player while it waits.
    constexpr game::Address DirectSoundDoWork{ 0x00219877 };
    /// Chooses the HRTF tables the 3D pass reads: void (), called at 0x8C748.
    constexpr game::Address DirectSoundUseLightHRTF{ 0x002182B6 };

    /// Applies staged spatial parameters together.
    ///
    /// @note IDirectSound: the first argument is the interface. XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSound_CommitDeferredSettings{ 0x0021ACF4 };
    /// Commits pending changes to the effects image.
    ///
    /// @note XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSound_CommitEffectData{ 0x00219677 };
    /// Creates a buffer through the device interface.
    ///
    /// @note XDK stdcall `(this, pdsbd, ppBuffer, pUnkOuter); ret 0x10`.
    constexpr game::Address IDirectSound_CreateSoundBuffer{ 0x0021B1EC };
    /// Installs the title's DSP program and returns its memory layout.
    ///
    /// @note XDK stdcall `(this, pvImage, dwSize, pImageLoc, ppImageDesc); ret 0x14`.
    constexpr game::Address IDirectSound_DownloadEffectsImage{ 0x002195FF };
    /// Selects headphone processing for the device.
    ///
    /// @note XDK stdcall `(this, fEnabled); ret 8`.
    constexpr game::Address IDirectSound_EnableHeadphones{ 0x0021968F };
    /// Reads a range of effect state into guest memory.
    ///
    /// @note XDK stdcall `(this, dwEffectIndex, dwOffset, pvData, dwDataSize); ret 0x14`.
    constexpr game::Address IDirectSound_GetEffectData{ 0x00219626 };
    /// Queries the mixer's peak levels.
    ///
    /// @note XDK stdcall `(this, pOutputLevels, bResetPeakValues); ret 0xC`.
    constexpr game::Address IDirectSound_GetOutputLevels{ 0x002196CB };
    /// Reads the console output layout.
    ///
    /// @note XDK stdcall `(this, pdwSpeakerConfig); ret 8`.
    constexpr game::Address IDirectSound_GetSpeakerConfig{ 0x002195E3 };
    /// Drops an interface reference.
    ///
    /// @note XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSound_Release{ 0x0021828A };
    /// Converts the title's positional units to metres.
    ///
    /// @note XDK stdcall `(this, flDistanceFactor, dwApply); ret 0xC`.
    constexpr game::Address IDirectSound_SetDistanceFactor{ 0x0021B210 };
    /// Adjusts the velocity contribution to perceived pitch.
    ///
    /// @note XDK stdcall `(this, flDopplerFactor, dwApply); ret 0xC`.
    constexpr game::Address IDirectSound_SetDopplerFactor{ 0x0021B234 };
    /// Updates a range of effect state.
    ///
    /// @note XDK stdcall `(this, dwEffectIndex, dwOffset, pvData, dwDataSize, dwApply); ret 0x18`.
    constexpr game::Address IDirectSound_SetEffectData{ 0x0021964D };
    /// Specifies the listener's room response.
    ///
    /// @note XDK stdcall `(this, pds3dl, dwApply); ret 0xC`.
    constexpr game::Address IDirectSound_SetI3DL2Listener{ 0x0021B330 };
    /// Reserves level margin for a destination bus.
    ///
    /// @note XDK stdcall `(this, dwMixBin, dwHeadroom); ret 0xC`.
    constexpr game::Address IDirectSound_SetMixBinHeadroom{ 0x002196AB };
    /// Sets listener forward and up vectors.
    ///
    /// @note XDK stdcall `(this, xFront, yFront, zFront, xTop, yTop, zTop, dwApply); ret 0x20`.
    constexpr game::Address IDirectSound_SetOrientation{ 0x0021B258 };
    /// Places the listener in the scene.
    ///
    /// @note XDK stdcall `(this, x, y, z, dwApply); ret 0x14`.
    constexpr game::Address IDirectSound_SetPosition{ 0x0021B2A2 };
    /// Adjusts distance attenuation.
    ///
    /// @note XDK stdcall `(this, flRolloffFactor, dwApply); ret 0xC`.
    constexpr game::Address IDirectSound_SetRolloffFactor{ 0x0021B2D7 };
    /// Supplies listener motion for Doppler calculations.
    ///
    /// @note XDK stdcall `(this, x, y, z, dwApply); ret 0x14`.
    constexpr game::Address IDirectSound_SetVelocity{ 0x0021B2FB };
    /// Starts voices waiting for a common boundary.
    ///
    /// @note XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSound_SynchPlayback{ 0x002196EB };

    /// Reads play and write cursors.
    ///
    /// @note IDirectSoundBuffer: the first argument is the buffer. XDK stdcall `(this, pdwPlayCursor,
    ///       pdwWriteCursor); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_GetCurrentPosition{ 0x0021980F };
    /// Queries playback flags.
    ///
    /// @note XDK stdcall `(this, pdwStatus); ret 8`.
    constexpr game::Address IDirectSoundBuffer_GetStatus{ 0x002197F3 };
    /// Starts buffer playback with the requested flags.
    ///
    /// @note XDK stdcall `(this, dwReserved1, dwReserved2, dwFlags); ret 0x10`.
    constexpr game::Address IDirectSoundBuffer_Play{ 0x00219773 };
    /// Drops an interface reference.
    ///
    /// @note XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSoundBuffer_Release{ 0x002182A0 };
    /// Submits spatial voice parameters together.
    ///
    /// @note XDK stdcall `(this, pds3db, dwApply); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_SetAllParameters{ 0x0021A18B };
    /// Replaces the sample memory associated with a buffer.
    ///
    /// @note XDK stdcall `(this, pvBufferData, dwBufferBytes); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_SetBufferData{ 0x0021A7FD };
    /// Seeks the playback cursor.
    ///
    /// @note XDK stdcall `(this, dwPlayCursor); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetCurrentPosition{ 0x0021982F };
    /// Configures voice filtering.
    ///
    /// @note XDK stdcall `(this, pFilterDesc); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetFilter{ 0x0021971F };
    /// Changes sample encoding and channel layout.
    ///
    /// @note XDK stdcall `(this, pwfxFormat); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetFormat{ 0x0021A7E1 };
    /// Sets the playback rate in hertz.
    ///
    /// @note XDK stdcall `(this, dwFrequency); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetFrequency{ 0x0021A137 };
    /// Reserves level margin before mixing.
    ///
    /// @note XDK stdcall `(this, dwHeadroom); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetHeadroom{ 0x0021973B };
    /// Describes the source's environmental response.
    ///
    /// @note XDK stdcall `(this, pds3db, dwApply); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_SetI3DL2Source{ 0x0021A1CF };
    /// Selects the repeating sample range.
    ///
    /// @note XDK stdcall `(this, dwLoopStart, dwLoopLength); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_SetLoopRegion{ 0x002197D3 };
    /// Assigns speaker and effect destinations.
    ///
    /// @note XDK stdcall `(this, pMixBins); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetMixBins{ 0x0021A16F };
    /// Adjusts the levels of routed destinations.
    ///
    /// @note XDK stdcall `(this, pMixBins); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetMixBinVolumes{ 0x00219757 };
    /// Routes the voice into another buffer.
    ///
    /// @note XDK stdcall `(this, pOutputBuffer); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetOutputBuffer{ 0x0021A153 };
    /// Selects the playable portion of the buffer.
    ///
    /// @note XDK stdcall `(this, dwPlayStart, dwPlayLength); ret 0xC`.
    constexpr game::Address IDirectSoundBuffer_SetPlayRegion{ 0x0021A1EF };
    /// Supplies a custom distance attenuation table.
    ///
    /// @note XDK stdcall `(this, pflPoints, dwPointCount, dwApply); ret 0x10`.
    constexpr game::Address IDirectSoundBuffer_SetRolloffCurve{ 0x0021A1AB };
    /// Sets voice gain in hundredths of a decibel.
    ///
    /// @note XDK stdcall `(this, lVolume); ret 8`.
    constexpr game::Address IDirectSoundBuffer_SetVolume{ 0x00219703 };
    /// Ends buffer playback.
    ///
    /// @note XDK stdcall `(this); ret 4`.
    constexpr game::Address IDirectSoundBuffer_Stop{ 0x00219797 };
    /// Submits a stop with timing and flags.
    ///
    /// @note XDK stdcall `(this, rtTimeStamp low, high, dwFlags); ret 0x10`.
    constexpr game::Address IDirectSoundBuffer_StopEx{ 0x002197AF };

    /// Acquires another reference to the stream.
    ///
    /// @note CDirectSoundStream, through its vtables or the C wrappers: the first argument is the stream. The
    ///       second vtable's AddRef and Release (0x2193A1, 0x2193AB) take 4 from the stream they are given and
    ///       jump here. XDK stdcall `(this); ret 4, vtable 0`.
    constexpr game::Address CDirectSoundStream_AddRef{ 0x00218D5D };
    /// Drops an interface reference.
    ///
    /// @note XDK stdcall `(this); ret 4, vtable 1`.
    constexpr game::Address CDirectSoundStream_Release{ 0x00218DA4 };
    /// Queries media packet requirements.
    ///
    /// @note XDK stdcall `(this, pInfo); ret 8, vtable 2`.
    constexpr game::Address CDirectSoundStream_GetInfo{ 0x00218DF2 };
    /// Queries playback flags.
    ///
    /// @note XDK stdcall `(this, pdwStatus); ret 8, vtable 3, which XMV calls (0x23F1E5)`.
    constexpr game::Address CDirectSoundStream_GetStatus{ 0x00218EF1 };
    /// Queues a media packet for playback.
    ///
    /// @note XDK stdcall `(this, pInputBuffer, pOutputBuffer); ret 0xC, vtable 4`.
    constexpr game::Address CDirectSoundStream_Process{ 0x00218F42 };
    /// Marks a break in the stream's sample sequence.
    ///
    /// @note XDK stdcall `(this); ret 4, vtable 5`.
    constexpr game::Address CDirectSoundStream_Discontinuity{ 0x00218E59 };
    /// Discards outstanding stream packets.
    ///
    /// @note XDK stdcall `(this); ret 4, vtable 6`.
    constexpr game::Address CDirectSoundStream_Flush{ 0x00218EA6 };
    /// Requests a flush with timing and flags.
    ///
    /// @note XDK stdcall `(this, rtTimeStamp low, high, dwFlags); ret 0x10`.
    constexpr game::Address CDirectSoundStream_FlushEx{ 0x0021900A };
    /// Controls suspension and synchronized resumption.
    ///
    /// @note XDK stdcall `(this, dwPause); ret 8`.
    constexpr game::Address CDirectSoundStream_Pause{ 0x00218FB9 };
    /// Reserves level margin before mixing.
    ///
    /// @note XDK stdcall `(this, dwHeadroom); ret 8`.
    constexpr game::Address CDirectSoundStream_SetHeadroom{ 0x0021953F };
    /// Assigns speaker and effect destinations.
    ///
    /// @note XDK stdcall `(this, pMixBins); ret 8`.
    constexpr game::Address CDirectSoundStream_SetMixBins{ 0x0021A0E5 };
    /// Adjusts the levels of routed destinations.
    ///
    /// @note XDK stdcall `(this, pMixBins); ret 8`.
    constexpr game::Address CDirectSoundStream_SetMixBinVolumes{ 0x00219591 };
    /// Sets voice gain in hundredths of a decibel.
    ///
    /// @note XDK stdcall `(this, lVolume); ret 8`.
    constexpr game::Address CDirectSoundStream_SetVolume{ 0x002194ED };
}
