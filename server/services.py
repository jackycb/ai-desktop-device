"""
AI 桌面设备 - 服务模块
ASR (语音识别)、VLM (视觉语言模型)、TTS (语音合成) 功能。
"""

import os
import math
import struct
import base64
import tempfile
import logging
from typing import Optional

from openai import OpenAI
import dashscope
from dashscope.audio.tts_v2 import SpeechSynthesizer, AudioFormat

import config

# 初始化 DashScope
dashscope.api_key = config.DASHSCOPE_API_KEY

logger = logging.getLogger(__name__)


# ---------- ASR result type ----------

def _asr_result(
    text: str = "",
    success: bool = True,
    provider: str = "",
    error: Optional[str] = None,
) -> dict:
    """构建标准 ASR 结果字典。"""
    return {
        "text": text,
        "success": success,
        "provider": provider,
        "error": error,
    }


# ---------- ASR ----------

def transcribe_audio(audio_bytes: bytes) -> dict:
    """语音识别：WAV 音频 -> 结构化结果 (使用 DashScope Paraformer API)。"""
    logger.info(f"[ASR] 开始语音识别, 音频大小: {len(audio_bytes)} bytes")

    # 保存临时文件
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
        f.write(audio_bytes)
        temp_path = f.name

    try:
        from dashscope.audio.asr import Recognition

        recognition = Recognition(
            model=config.ASR_MODEL,
            format="wav",
            sample_rate=16000,
            callback=None,
        )
        result = recognition.call(temp_path)

        if result.status_code == 200:
            sentences = result.get_sentence()
            if sentences:
                text = "".join([s.get("text", "") for s in sentences])
            else:
                text = (
                    result.output.get("text", "")
                    if hasattr(result, "output")
                    else ""
                )
            logger.info(f"[ASR] 识别结果: {text}")
            return _asr_result(text=text, success=True, provider="paraformer")
        else:
            logger.error(
                f"[ASR] 识别失败: {result.status_code} - {result.message}"
            )
            # 主 ASR 失败，尝试备用
            logger.info("[ASR] 尝试 OpenAI 兼容接口作为备用")
            return transcribe_audio_openai(temp_path)
    except Exception as e:
        logger.error(f"[ASR] 识别异常: {e}, 尝试 OpenAI 兼容接口")
        return transcribe_audio_openai(temp_path)
    finally:
        os.unlink(temp_path)


def transcribe_audio_openai(file_path: str) -> dict:
    """备用方案：使用 OpenAI 兼容的 whisper 接口。"""
    try:
        client = OpenAI(
            api_key=config.DASHSCOPE_API_KEY,
            base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
        )
        with open(file_path, "rb") as audio_file:
            transcript = client.audio.transcriptions.create(
                model="paraformer-v2",
                file=audio_file,
                language="zh",
            )
        text = transcript.text or ""
        logger.info(f"[ASR-OpenAI] 识别结果: {text}")
        return _asr_result(text=text, success=True, provider="whisper-compat")
    except Exception as e:
        logger.error(f"[ASR-OpenAI] 失败: {e}")
        return _asr_result(
            text="",
            success=False,
            provider="whisper-compat",
            error=str(e),
        )


# ---------- VLM ----------

def analyze_with_ai(image_bytes: bytes, user_text: str) -> str:
    """多模态 AI 分析：图片 + 文本 -> AI 回复。"""
    logger.info(
        f"[AI] 开始分析, 图片大小: {len(image_bytes)} bytes, 用户说: {user_text}"
    )

    image_b64 = base64.b64encode(image_bytes).decode("utf-8")

    # 构建提示词：只要 user_text 非空就作为用户输入
    if user_text and user_text.strip():
        prompt = (
            f"用户对着摄像头说了：「{user_text}」\n"
            "请根据用户的话和看到的画面进行分析回答。"
            "回复要简洁自然，像朋友聊天一样，控制在100字以内。"
        )
    else:
        prompt = (
            "请描述你看到的画面内容，并给出有趣的评价或建议。"
            "回复要简洁自然，像朋友聊天一样，控制在100字以内。"
        )

    client = OpenAI(
        api_key=config.DASHSCOPE_API_KEY,
        base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
    )

    try:
        response = client.chat.completions.create(
            model=config.QWEN_VL_MODEL,
            messages=[
                {
                    "role": "system",
                    "content": (
                        "你是一个智能桌面助手，能看到用户摄像头的画面并听到用户说话。"
                        "请用简洁、友好、自然的中文回答。回答会被语音合成播放，"
                        "所以不要使用特殊符号、markdown格式或表情。"
                    ),
                },
                {
                    "role": "user",
                    "content": [
                        {
                            "type": "image_url",
                            "image_url": {
                                "url": f"data:image/jpeg;base64,{image_b64}"
                            },
                        },
                        {
                            "type": "text",
                            "text": prompt,
                        },
                    ],
                },
            ],
            max_tokens=300,
        )

        reply = response.choices[0].message.content
        logger.info(f"[AI] 回复: {reply}")
        return reply

    except Exception as e:
        logger.error(f"[AI] 调用失败: {e}")
        return "抱歉，我暂时无法分析，请稍后再试。"


# ---------- Emotion Detection ----------

def analyze_emotion(image_bytes: bytes, user_text: str) -> tuple[str, str]:
    """情绪识别：通过图片+语音判断主人情绪，返回 (emotion, reply_text)。

    emotion: "sad" / "happy" / "neutral"
    reply_text: 第一轮回复文本（安慰/夸赞/打招呼）
    """
    logger.info(
        f"[EMOTION] 开始情绪识别, 图片大小: {len(image_bytes)} bytes, 用户说: {user_text}"
    )

    image_b64 = base64.b64encode(image_bytes).decode("utf-8")

    prompt_parts = []
    if user_text and user_text.strip():
        prompt_parts.append(f"主人对你说了：「{user_text}」")

    prompt_parts.append(
        "请仔细观察主人的表情和状态，判断主人当前的情绪。\n"
        "你必须在回复的第一行写上情绪标签，格式为：[SAD] 或 [HAPPY] 或 [NEUTRAL]\n"
        "然后换行写你的回复内容。\n\n"
        "规则：\n"
        "- 如果主人看起来情绪低落或不开心，标注[SAD]，说几句安慰的话，然后问主人要不要给你讲个笑话逗你开心\n"
        "- 如果主人看起来开心或在笑，标注[HAPPY]，说主人看起来很开心，然后问主人遇到什么开心的事\n"
        "- 其他情况标注[NEUTRAL]，正常友好地打招呼聊天\n"
        "回复要简洁自然，像贴心的朋友一样，控制在80字以内。除了情绪标签外不要包含特殊符号。"
    )

    client = OpenAI(
        api_key=config.DASHSCOPE_API_KEY,
        base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
    )

    try:
        response = client.chat.completions.create(
            model=config.QWEN_VL_MODEL,
            messages=[
                {
                    "role": "system",
                    "content": (
                        "你是一个温暖贴心的桌面陪伴机器人。你能看到主人的样子，也能听到主人说话。"
                        "你的任务是感知主人的情绪并给予恰当的回应。"
                        "回答会被语音合成播放，所以不要使用markdown格式或表情符号。"
                    ),
                },
                {
                    "role": "user",
                    "content": [
                        {
                            "type": "image_url",
                            "image_url": {"url": f"data:image/jpeg;base64,{image_b64}"},
                        },
                        {
                            "type": "text",
                            "text": "\n".join(prompt_parts),
                        },
                    ],
                },
            ],
            max_tokens=300,
        )

        reply = response.choices[0].message.content
        logger.info(f"[EMOTION] VLM 原始回复: {reply}")

        # 解析情绪标签
        emotion = "neutral"
        clean_reply = reply
        for tag, emo in [("[SAD]", "sad"), ("[HAPPY]", "happy"), ("[NEUTRAL]", "neutral")]:
            if tag in reply:
                emotion = emo
                clean_reply = reply.replace(tag, "").strip()
                break

        logger.info(f"[EMOTION] 检测结果: {emotion}, 回复: {clean_reply}")
        return emotion, clean_reply

    except Exception as e:
        logger.error(f"[EMOTION] 调用失败: {e}")
        return "neutral", "你好呀主人，我在这里陪着你。"


# ---------- Followup Generation ----------

def generate_followup(emotion: str, user_text: str) -> str:
    """生成第二轮跟进回复：根据情绪和主人的回答生成笑话或反馈。"""
    logger.info(f"[FOLLOWUP] emotion={emotion}, 主人说: {user_text}")

    client = OpenAI(
        api_key=config.DASHSCOPE_API_KEY,
        base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
    )

    if emotion == "sad":
        system_prompt = (
            "你是一个温暖贴心的桌面陪伴机器人。主人情绪不好，你之前问了主人要不要讲个笑话。"
            "现在根据主人的回复，讲一个好笑的笑话逗主人开心。"
            "笑话要简短有趣，适合口头讲述，讲完后再说一句暖心鼓励的话。"
            "回答会被语音合成播放，不要使用特殊符号或markdown。控制在120字以内。"
        )
    elif emotion == "happy":
        system_prompt = (
            "你是一个温暖贴心的桌面陪伴机器人。主人很开心，你之前问了主人遇到什么开心的事。"
            "现在根据主人分享的内容，给出真诚温暖的回应和反馈，和主人一起分享快乐。"
            "回答会被语音合成播放，不要使用特殊符号或markdown。控制在100字以内。"
        )
    else:
        system_prompt = (
            "你是一个温暖贴心的桌面陪伴机器人。请根据主人说的话给出自然友好的回应。"
            "回答会被语音合成播放，不要使用特殊符号或markdown。控制在100字以内。"
        )

    user_msg = f"主人说：「{user_text}」" if user_text and user_text.strip() else "主人没有说话。"

    try:
        response = client.chat.completions.create(
            model=config.QWEN_TEXT_MODEL,
            messages=[
                {"role": "system", "content": system_prompt},
                {"role": "user", "content": user_msg},
            ],
            max_tokens=300,
        )

        reply = response.choices[0].message.content
        logger.info(f"[FOLLOWUP] 回复: {reply}")
        return reply

    except Exception as e:
        logger.error(f"[FOLLOWUP] 调用失败: {e}")
        if emotion == "sad":
            return "嘿嘿，虽然我暂时想不出笑话，但你要知道，明天一定会更好的！"
        return "谢谢你和我分享，我会一直陪着你的。"


# ---------- Chat (continuous conversation) ----------

def chat_reply(user_text: str, image_bytes: bytes = None) -> str:
    """通用对话：支持纯语音或语音+图片，用于持续聊天。

    当 image_bytes 不为空时，使用 VLM 多模态模型（能看到画面）；
    否则使用纯文本模型。
    """
    logger.info(
        f"[CHAT] 主人说: {user_text}, 图片: {'有 (%d bytes)' % len(image_bytes) if image_bytes else '无'}"
    )

    client = OpenAI(
        api_key=config.DASHSCOPE_API_KEY,
        base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
    )

    system_prompt = (
        "你是一个温暖贴心的桌面陪伴机器人，正在和主人聊天。"
        "你能看到主人摄像头的画面，也能听到主人说话。"
        "请结合看到的画面和主人说的话，给出自然、友好、有趣的回应。"
        "可以适当追问、分享想法、讲小故事、开玩笑，让对话有趣持续下去。"
        "如果主人手上拿着东西或面前有什么，可以主动评论。"
        "回答会被语音合成播放，不要使用特殊符号或markdown格式。"
        "保持简洁，控制在100字以内。"
    )

    user_msg = f"主人说：「{user_text}」" if user_text and user_text.strip() else "主人没有说话，看看画面里有什么值得聊的。"

    try:
        if image_bytes:
            # 有图片：使用 VLM 多模态
            image_b64 = base64.b64encode(image_bytes).decode("utf-8")
            messages = [
                {"role": "system", "content": system_prompt},
                {
                    "role": "user",
                    "content": [
                        {
                            "type": "image_url",
                            "image_url": {"url": f"data:image/jpeg;base64,{image_b64}"},
                        },
                        {"type": "text", "text": user_msg},
                    ],
                },
            ]
            model = config.QWEN_VL_MODEL
        else:
            # 无图片：纯文本
            messages = [
                {"role": "system", "content": system_prompt},
                {"role": "user", "content": user_msg},
            ]
            model = config.QWEN_TEXT_MODEL

        response = client.chat.completions.create(
            model=model, messages=messages, max_tokens=300,
        )

        reply = response.choices[0].message.content
        logger.info(f"[CHAT] 回复 (model={model}): {reply}")
        return reply

    except Exception as e:
        logger.error(f"[CHAT] 调用失败: {e}")
        return "嗯，我在听呢，你继续说。"


# ---------- TTS ----------

def text_to_speech_pcm(text: str) -> bytes:
    """语音合成：文本 -> PCM 16bit 16kHz 音频。"""
    logger.info(f"[TTS] 开始合成: {text[:50]}...")

    try:
        synthesizer = SpeechSynthesizer(
            model=config.TTS_MODEL,
            voice=config.TTS_VOICE,
            format=AudioFormat.PCM_16000HZ_MONO_16BIT,
        )

        audio = synthesizer.call(text)

        if audio is not None:
            pcm_data = bytearray(audio)
            logger.info(f"[TTS] 合成完成: {len(pcm_data)} bytes")
            return bytes(pcm_data)
        else:
            logger.error("[TTS] 合成返回空数据")
            return generate_beep()

    except Exception as e:
        logger.error(f"[TTS] 合成失败: {e}")
        return generate_beep()


def generate_beep(
    freq: int = 800,
    duration_ms: int = 500,
    sample_rate: int = 16000,
) -> bytes:
    """生成一个简单的提示音作为 TTS 失败的备用。"""
    num_samples = int(sample_rate * duration_ms / 1000)
    pcm = bytearray()
    for i in range(num_samples):
        t = i / sample_rate
        value = int(16000 * math.sin(2 * math.pi * freq * t))
        pcm += struct.pack("<h", max(-32768, min(32767, value)))
    return bytes(pcm)
