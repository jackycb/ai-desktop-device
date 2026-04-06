#!/usr/bin/env python3
"""测试 TTS PCM 输出质量"""
import os
import sys
import struct
import wave

api_key = os.environ.get("DASHSCOPE_API_KEY", "")
if not api_key:
    print("错误: 请设置 DASHSCOPE_API_KEY 环境变量")
    print("  export DASHSCOPE_API_KEY=your-key-here")
    sys.exit(1)

from dashscope.audio.tts_v2 import SpeechSynthesizer, AudioFormat

s = SpeechSynthesizer(
    model="cosyvoice-v1",
    voice="longxiaochun",
    format=AudioFormat.PCM_16000HZ_MONO_16BIT,
)
pcm = s.call("你好，这是一个音频测试，如果你能清楚听到这段话，说明音频质量是正常的。")

print(f"PCM 大小: {len(pcm)} bytes")
print(f"时长: {len(pcm)/2/16000:.2f} 秒")

# 采样值范围
all_samples = struct.unpack("<" + "h" * (len(pcm) // 2), pcm)
print(f"采样数: {len(all_samples)}")
print(f"最大值: {max(all_samples)}")
print(f"最小值: {min(all_samples)}")
print(f"前20采样: {all_samples[:20]}")

# 保存为 WAV
with wave.open("/tmp/tts_test.wav", "w") as wf:
    wf.setnchannels(1)
    wf.setsampwidth(2)
    wf.setframerate(16000)
    wf.writeframes(pcm)
print("已保存 /tmp/tts_test.wav")

# 同时保存 raw PCM
with open("/tmp/tts_test.pcm", "wb") as f:
    f.write(pcm)
print("已保存 /tmp/tts_test.pcm")
