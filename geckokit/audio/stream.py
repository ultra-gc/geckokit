"""AST files, the game's streamed music (https://wiki.tockdom.com/wiki/AST_(File_Format))."""
import struct
import wave
from collections import namedtuple
from pathlib import Path

import numpy as np

ADPCM, PCM = 0, 1
HEADER = struct.Struct(">4sIHHHHIIIII4xB23x")
BLOCK_HEADER = struct.Struct(">4sI24x")
BLOCK_SIZE = 0x2760
LOOPED = 0xFFFF
FULL_VOLUME = 127
Info = namedtuple("Info", "format channels looped rate samples loop_start loop_end volume")
# 9 bytes for 16 samples: scale and coefficient pair in one byte, then a nibble per sample. Decoded as Arookas does
# (MIT, mareep in flaaffy), and as AFC in ffmpeg.
COEFFICIENTS = ((0, 0), (2048, 0), (0, 2048), (1024, 1024), (4096, -2048), (3584, -1536), (3072, -1024),
                (4608, -2560), (4200, -2248), (4800, -2300), (5120, -3072), (2048, -2048), (1024, -1024),
                (-1024, 1024), (-1024, 0), (-2048, 0))
# Every pair with every scale up to 1 << 12, as the DSP's 16-bit step overflows above
PAIRS, SCALES = np.repeat(np.arange(16), 13), np.tile(np.arange(13), 16)
# Frames per segment of the encoder. Shorter segments need more rounds to agree with the one before.
SEGMENT = 1024
# 32 bits hold the prediction: 8192 * 32768 at most
NEWER, OLDER = (np.array(COEFFICIENTS, np.int32)[PAIRS, k] for k in (0, 1))
STEPS = np.int32(1) << SCALES.astype(np.int32)
PER_STEP = 1 / STEPS
FRAMES_PER_BLOCK = BLOCK_SIZE // 9


def info(path):
    with open(path, "rb") as file:
        header = HEADER.unpack(file.read(HEADER.size))
    magic, _, kind, _, channels, looped, rate, samples, start, end, _, volume = header
    assert magic == b"STRM", f"{path} isn't an AST file"
    return Info(kind, channels, looped == LOOPED, rate, samples, start, end, volume)


def adpcm(data, history):
    """One channel of a block; history carries the last two samples across blocks."""
    out, (last, penult) = [], history
    for frame in range(0, len(data) - 8, 9):
        scale, (newer, older) = 1 << (data[frame] >> 4), COEFFICIENTS[data[frame] & 0xF]
        for byte in data[frame + 1:frame + 9]:
            for nibble in (byte >> 4, byte & 0xF):
                sample = (nibble - 16 if nibble > 7 else nibble) * scale + ((newer * last + older * penult) >> 11)
                penult, last = last, max(-32768, min(32767, sample))
                out.append(last)
    history[:] = last, penult
    return np.array(out, np.int16)


def best_frames(samples, history, pair_0):
    """Per row the candidate with the least error for a frame of samples (n, 16) after history (n, 2) of (last,
    penult), leaving out those that clamp, and only pair 0 where pair_0: the choice, its nibbles and the history
    after."""
    samples = samples.astype(np.int32)
    y1, y2 = history[:, 0, None].astype(np.int32), history[:, 1, None].astype(np.int32)
    shape = (len(history), len(PAIRS))
    # Exact in floats, as it stays below 2 ** 53
    error, clamped, nibbles = np.zeros(shape), np.zeros(shape, bool), np.empty((16, *shape), np.int8)
    for i in range(16):
        sample = samples[:, i, None]
        predicted = (NEWER * y1 + OLDER * y2) >> 11
        nibble = np.clip(np.rint((sample - predicted) * PER_STEP), -8, 7).astype(np.int32)
        y = nibble * STEPS + predicted
        kept = np.clip(y, -32768, 32767)
        clamped |= kept != y
        difference = (kept - sample).astype(np.float64)
        error += difference * difference
        nibbles[i], y1, y2 = nibble, kept, y1
    error[clamped | pair_0[:, None] & (PAIRS != 0)] = np.inf
    best = np.argmin(error, 1)
    rows = np.arange(len(best))
    return best, nibbles[:, rows, best].T, np.stack([y1[rows, best], y2[rows, best]], 1).astype(np.int64)


def encoded_frames(channels, loop_frame=None):
    """The frames of channels (n, samples) as (n, frames, 9) bytes and the history after each frame (n, frames, 2).
    The greedy choice runs on segments of every channel at once, each starting from the source's samples before it as
    a guess of the history. A segment whose guess was wrong runs again from the real end of the one before, until it
    reaches a frame with the same history as before, after which nothing changes. The result is the same as encoding
    one frame after another."""
    channels = np.asarray(channels, np.int64)
    assert channels.min(initial=0) >= -32768 and channels.max(initial=0) <= 32767, "not 16-bit samples"
    count = -(-channels.shape[1] // 16)
    length = SEGMENT if count >= 4 * SEGMENT else max(count, 1)
    per_channel = -(-count // length)
    samples = np.zeros((len(channels), per_channel * length * 16), np.int64)
    samples[:, :channels.shape[1]] = channels
    frames = samples.reshape(-1, length, 16)
    first = np.arange(len(frames)) % per_channel == 0
    forced = np.zeros(frames.shape[:2], bool)
    if loop_frame is not None:
        forced.reshape(len(channels), -1)[:, loop_frame] = True
    flat = frames.reshape(len(frames), length * 16)
    start = np.zeros((len(frames), 2), np.int64)
    start[1:] = flat[:-1, :-3:-1]
    start[first] = 0
    choice = np.zeros(frames.shape[:2], np.int64)
    nibbles = np.zeros(frames.shape, np.int8)
    history = np.zeros((*frames.shape[:2], 2), np.int64)
    which, now, again = np.arange(len(frames)), start, False
    while len(which):
        for frame in range(length):
            best, nibble, now = best_frames(frames[which, frame], now, forced[which, frame])
            same = (history[which, frame] == now).all(1) & again
            choice[which, frame], nibbles[which, frame], history[which, frame] = best, nibble, now
            which, now = which[~same], now[~same]
            if not len(which):
                break
        real = np.zeros_like(start)
        real[1:] = history[:-1, -1]
        real[first] = 0
        which = np.flatnonzero((real != start).any(1))
        start[which] = real[which]
        now, again = real[which], True
    packed = (nibbles & 0xF).astype(np.uint8)
    data = np.concatenate([(SCALES[choice] << 4 | PAIRS[choice])[..., None],
                           packed[..., 0::2] << 4 | packed[..., 1::2]], 2).astype(np.uint8)
    frames_per_channel = per_channel * length
    return (data.reshape(len(channels), frames_per_channel, 9)[:, :count],
            history.reshape(len(channels), frames_per_channel, 2)[:, :count])


def encode_adpcm(samples, loop_frame=None):
    """16-bit samples as the frames adpcm decodes, from zero history. Each frame takes the pair and scale with the least
    error, leaving out those that would clamp, where the DSP's ucodes may differ, and only pair 0 on loop_frame.
    Samples of (channels, count) give a list of frames per channel."""
    samples = np.asarray(samples)
    data = [frames.tobytes() for frames in encoded_frames(np.atleast_2d(samples), loop_frame)[0]]
    return data[0] if samples.ndim == 1 else data


def to_wav(path, wav):
    """Writes an AST as a WAV, stopping at the end of the file if the last block is cut short."""
    stream = info(path)
    data = Path(path).read_bytes()
    channels = [[] for _ in range(stream.channels)]
    histories = [[0, 0] for _ in range(stream.channels)]
    at = HEADER.size
    while at + BLOCK_HEADER.size <= len(data):
        size = BLOCK_HEADER.unpack_from(data, at)[1]
        at += BLOCK_HEADER.size
        for channel, history in zip(channels, histories):
            block = data[at:at + size]
            pcm = np.frombuffer(block[:len(block) & -2], ">i2")
            channel.append(adpcm(block, history) if stream.format == ADPCM else pcm)
            at += size
    length = min(stream.samples, *(sum(map(len, channel)) for channel in channels))
    samples = np.stack([np.concatenate(channel)[:length] for channel in channels], axis=1)
    with wave.open(str(wav), "wb") as out:
        out.setnchannels(stream.channels)
        out.setsampwidth(2)
        out.setframerate(stream.rate)
        out.writeframes(samples.astype("<i2").tobytes())


def from_wav(wav, path, loop_start):
    """A looped PCM AST at full volume."""
    with wave.open(str(wav), "rb") as source:
        assert source.getsampwidth() == 2, f"{wav} isn't 16 bit"
        channels, rate, count = source.getnchannels(), source.getframerate(), source.getnframes()
        samples = np.frombuffer(source.readframes(count), "<i2").reshape(-1, channels).astype(">i2")
    blocks = bytearray()
    for first in range(0, count, BLOCK_SIZE // 2):
        block = samples[first:first + BLOCK_SIZE // 2]
        size = (len(block) * 2 + 31) & -32
        blocks += BLOCK_HEADER.pack(b"BLCK", size)
        for channel in range(channels):
            blocks += block[:, channel].tobytes().ljust(size, b"\0")
    Path(path).write_bytes(HEADER.pack(b"STRM", len(blocks), PCM, 16, channels, LOOPED, rate, count, loop_start, count,
                                       BLOCK_SIZE, FULL_VOLUME) + blocks)


def write_adpcm(path, samples, rate, loop_start, volume):
    """A looped ADPCM AST of samples (count, channels), looping from loop_start to the end, in jatast's layout (XAYRGA,
    MIT), which the game plays: each block header holds every channel's history after the block, zeros in the last,
    and the loop starts on a frame of pair 0, which decodes the same from any history."""
    count, channels = samples.shape
    assert count % 16 == 0 and loop_start % 16 == 0, "the DSP loops on whole frames of 16 samples"
    # JASAramStream loops by block and asserts this
    assert loop_start // (FRAMES_PER_BLOCK * 16) < (count - 1) // (FRAMES_PER_BLOCK * 16), "the loop is too short"
    data, history = encoded_frames(samples.T, loop_start // 16)
    frames = count // 16
    blocks = bytearray()
    for first in range(0, frames, FRAMES_PER_BLOCK):
        end = min(first + FRAMES_PER_BLOCK, frames)
        size = ((end - first) * 9 + 31) & -32
        slots = history[:, end - 1].ravel().tolist() if end < frames else []
        blocks += struct.pack(">4sI12h", b"BLCK", size, *(slots + [0] * (12 - len(slots))))
        for channel in data:
            blocks += channel[first:end].tobytes().ljust(size, b"\0")
    Path(path).write_bytes(HEADER.pack(b"STRM", len(blocks), ADPCM, 16, channels, LOOPED, rate, count, loop_start,
                                       count, BLOCK_SIZE, volume) + blocks)
