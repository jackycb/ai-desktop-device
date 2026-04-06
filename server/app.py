"""
AI 桌面设备 - 阿里云服务端
功能：
1. 接收 ESP32 上传的图片(JPEG) + 音频(WAV)
2. 调用阿里云 DashScope API:
   - Paraformer 语音识别(ASR): WAV -> 文本
   - Qwen-VL 多模态理解: 图片 + 文本 -> AI分析结果
   - CosyVoice 语音合成(TTS): 文本 -> PCM音频
3. 返回 PCM 音频流给设备播放
"""

import sys
import logging
from flask import Flask, request, Response, jsonify, g
from werkzeug.exceptions import RequestEntityTooLarge

import config
from auth import init_auth
from services import (
    transcribe_audio, analyze_with_ai, text_to_speech_pcm,
    analyze_emotion, generate_followup, chat_reply,
)

# ==================== Flask App ====================
app = Flask(__name__)
app.config["MAX_CONTENT_LENGTH"] = config.MAX_REQUEST_SIZE

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s %(levelname)s [%(name)s] %(message)s",
)
logger = logging.getLogger(__name__)

# --- 注册 request_id 分配 + 认证钩子（request_id 先于 auth 执行） ---
init_auth(app)


# --- 统一错误响应 ---

def json_error(code: int, message: str, status: int):
    """构建统一 JSON 错误响应，自动附带 request_id 和 X-Request-Id 头。"""
    rid = getattr(g, "request_id", "unknown")
    resp = jsonify({"code": code, "message": message, "request_id": rid})
    resp.status_code = status
    resp.headers["X-Request-Id"] = rid
    return resp


# --- 请求级别钩子 ---

@app.after_request
def log_response(response):
    """在响应中附加 request_id，并记录完成日志。"""
    request_id = getattr(g, "request_id", "unknown")
    response.headers.setdefault("X-Request-Id", request_id)
    logger.info(
        f"[{request_id}] {request.method} {request.path} "
        f"完成 status={response.status_code}"
    )
    return response


@app.errorhandler(413)
@app.errorhandler(RequestEntityTooLarge)
def handle_request_too_large(e):
    """请求体超过 MAX_CONTENT_LENGTH 时返回 413。"""
    rid = getattr(g, "request_id", "unknown")
    logger.warning(f"[{rid}] 请求体过大 (限制 {config.MAX_REQUEST_SIZE} bytes)")
    return json_error(
        41301,
        f"request entity too large (max {config.MAX_REQUEST_SIZE} bytes)",
        413,
    )


# ==================== 路由 ====================

def _extract_optional_image_bytes(rid: str):
    """从请求中提取并校验可选图片，返回 bytes 或 None。"""
    if "image" not in request.files:
        return None

    image_file = request.files["image"]

    if image_file.content_type and image_file.content_type not in config.ALLOWED_IMAGE_TYPES:
        logger.warning(f"[{rid}] 不支持的图片类型: {image_file.content_type}, 跳过图片")
        return None

    image_bytes = image_file.read()

    if len(image_bytes) > config.MAX_IMAGE_SIZE:
        logger.warning(f"[{rid}] 图片过大: {len(image_bytes)} bytes, 跳过图片")
        return None

    if len(image_bytes) == 0:
        return None

    logger.info(f"[{rid}] 图片大小: {len(image_bytes)} bytes")
    return image_bytes


def _extract_audio_text(rid: str) -> str:
    """从请求中提取音频并做 ASR，返回识别文本（可能为空）。"""
    if "audio" not in request.files:
        logger.info(f"[{rid}] 未收到音频")
        return ""

    audio_file = request.files["audio"]

    if audio_file.content_type and audio_file.content_type not in config.ALLOWED_AUDIO_TYPES:
        logger.warning(f"[{rid}] 不支持的音频类型: {audio_file.content_type}, 跳过 ASR")
        return ""

    audio_bytes = audio_file.read()
    logger.info(f"[{rid}] 音频大小: {len(audio_bytes)} bytes")

    if len(audio_bytes) > config.MAX_AUDIO_SIZE:
        logger.warning(f"[{rid}] 音频过大: {len(audio_bytes)} bytes, 跳过 ASR")
        return ""

    if len(audio_bytes) <= 44:  # WAV header is 44 bytes
        return ""

    asr_result = transcribe_audio(audio_bytes)
    if asr_result["success"]:
        logger.info(f"[{rid}] ASR 成功 (provider={asr_result['provider']}): '{asr_result['text']}'")
        return asr_result["text"]

    logger.warning(f"[{rid}] ASR 失败 (provider={asr_result['provider']}): {asr_result['error']}")
    return ""


def _build_pcm_response(ai_reply: str, extra_headers: dict = None) -> Response:
    """将 AI 文本回复转为 PCM 音频 Response。"""
    pcm_audio = text_to_speech_pcm(ai_reply)
    if not pcm_audio:
        logger.error("TTS 返回空数据")

    headers = {"Content-Length": str(len(pcm_audio))}
    ai_reply_hex = ai_reply.encode("utf-8").hex()
    if len(ai_reply_hex) <= 4096:
        headers["X-AI-Reply"] = ai_reply_hex
    if extra_headers:
        headers.update(extra_headers)

    return Response(pcm_audio, mimetype="application/octet-stream", headers=headers)


@app.route("/api/analyze", methods=["POST"])
def analyze():
    """主接口：支持 emotion_detect / followup / 默认分析三种模式。"""
    rid = g.request_id
    mode = request.args.get("mode", "emotion_detect")
    logger.info(f"[{rid}] ========== 收到分析请求 (mode={mode}) ==========")

    # ==================== chat 模式：持续对话，支持可选图片 ====================
    if mode == "chat":
        user_text = _extract_audio_text(rid)
        image_bytes = _extract_optional_image_bytes(rid)

        ai_reply = chat_reply(user_text, image_bytes)
        if not ai_reply:
            ai_reply = "嗯，我在听呢，你继续说。"

        logger.info(f"[{rid}] [CHAT] 回复: {ai_reply}")
        logger.info(f"[{rid}] ========== 请求处理完成 ==========")
        return _build_pcm_response(ai_reply)

    # ==================== followup 模式：仅需音频 ====================
    if mode == "followup":
        emotion = request.args.get("emotion", "neutral")
        user_text = _extract_audio_text(rid)

        ai_reply = generate_followup(emotion, user_text)
        if not ai_reply:
            ai_reply = "谢谢你和我分享，我会一直陪着你的。"

        logger.info(f"[{rid}] [FOLLOWUP] 回复: {ai_reply}")
        logger.info(f"[{rid}] ========== 请求处理完成 ==========")
        return _build_pcm_response(ai_reply)

    # ==================== emotion_detect / 默认模式：需要图片 ====================
    # --- 1. 校验图片（必需） ---
    image_bytes = _extract_optional_image_bytes(rid)
    if not image_bytes:
        logger.error(f"[{rid}] 缺少有效图片")
        return json_error(40001, "missing or invalid image", 400)

    # --- 2. ASR ---
    user_text = _extract_audio_text(rid)

    # --- 3. AI 分析 ---
    if mode == "emotion_detect":
        emotion, ai_reply = analyze_emotion(image_bytes, user_text)
        need_followup = emotion in ("sad", "happy")
        logger.info(f"[{rid}] [EMOTION] {emotion}, need_followup={need_followup}")

        extra_headers = {
            "X-Emotion": emotion,
            "X-Need-Followup": "true" if need_followup else "false",
        }
    else:
        # 兼容旧模式
        ai_reply = analyze_with_ai(image_bytes, user_text)
        extra_headers = {}

    if not ai_reply:
        ai_reply = "抱歉，我暂时无法分析，请稍后再试。"

    logger.info(f"[{rid}] 返回回复: {ai_reply[:80]}")
    logger.info(f"[{rid}] ========== 请求处理完成 ==========")
    return _build_pcm_response(ai_reply, extra_headers)


@app.route("/health", methods=["GET"])
def health():
    """健康检查（无需认证）。"""
    return {"status": "ok", "message": "AI Desktop Device Server Running"}


# ==================== 启动 ====================

if __name__ == "__main__":
    logger.info("============================")
    logger.info("  AI 桌面设备服务端启动")

    # --- 启动期配置校验 ---
    if not config.DASHSCOPE_API_KEY:
        logger.critical("  DASHSCOPE_API_KEY 未配置! 服务无法正常工作。")
        logger.critical("  请设置环境变量或在 server/.env 中配置。")
        sys.exit(1)
    logger.info("  DashScope API Key: 已配置")

    if config.DEVICE_TOKEN:
        logger.info("  认证: 已启用")
    else:
        logger.warning("  认证: 未启用 (DEVICE_TOKEN 为空，开发模式)")

    logger.info(f"  请求体上限: {config.MAX_REQUEST_SIZE} bytes")
    if config.MAX_REQUEST_SIZE < 1 * 1024 * 1024:
        logger.warning("  MAX_REQUEST_SIZE 小于 1MB，可能导致正常请求被拒绝")

    logger.info("============================\n")

    app.run(host="0.0.0.0", port=5000, debug=False)
