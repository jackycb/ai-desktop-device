"""
AI 桌面设备 - 配置模块
从环境变量读取所有配置，提供合理默认值。
自动加载 .env 文件（如果存在）。
"""

import os

# 自动加载 .env（开发环境便利，生产环境可忽略）
try:
    from dotenv import load_dotenv
    load_dotenv()
except ImportError:
    pass  # python-dotenv 未安装时静默跳过，依赖系统环境变量


# DashScope API Key (required for all AI services)
DASHSCOPE_API_KEY = os.environ.get("DASHSCOPE_API_KEY", "")

# Device authentication token
DEVICE_TOKEN = os.environ.get("DEVICE_TOKEN", "")

# --- Size limits ---
MAX_IMAGE_SIZE = 5 * 1024 * 1024   # 5 MB
MAX_AUDIO_SIZE = 2 * 1024 * 1024   # 2 MB
# Flask MAX_CONTENT_LENGTH: 总请求体上限（image + audio + multipart overhead）
MAX_REQUEST_SIZE = int(os.environ.get(
    "MAX_REQUEST_SIZE",
    str(MAX_IMAGE_SIZE + MAX_AUDIO_SIZE + 1 * 1024 * 1024),  # 8 MB default
))

# --- Allowed MIME types ---
ALLOWED_IMAGE_TYPES = ["image/jpeg", "image/png"]
ALLOWED_AUDIO_TYPES = ["audio/wav", "audio/wave", "audio/x-wav"]

# --- Model configuration ---
QWEN_VL_MODEL = os.environ.get("QWEN_VL_MODEL", "qwen-vl-max")
QWEN_TEXT_MODEL = os.environ.get("QWEN_TEXT_MODEL", "qwen-plus")
ASR_MODEL = os.environ.get("ASR_MODEL", "paraformer-realtime-v2")
TTS_MODEL = os.environ.get("TTS_MODEL", "cosyvoice-v1")
TTS_VOICE = os.environ.get("TTS_VOICE", "longxiaochun")
TTS_SAMPLE_RATE = int(os.environ.get("TTS_SAMPLE_RATE", "16000"))
