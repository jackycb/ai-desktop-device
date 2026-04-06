"""
AI 桌面设备 - 认证模块
Bearer token 认证，可扩展为签名认证。
"""

import hmac
import uuid
import logging
from flask import request, g

from config import DEVICE_TOKEN

logger = logging.getLogger(__name__)


def _token_match(provided: str, expected: str) -> bool:
    """常量时间比较，防止计时侧信道。"""
    return hmac.compare_digest(provided.encode(), expected.encode())


def verify_request(req) -> tuple[bool, str]:
    """
    验证请求的认证信息。

    支持两种方式:
      1. Authorization: Bearer <token>
      2. X-Device-Token: <token>

    返回 (is_valid, reason)。
    可替换为签名验证等更安全的方式。
    """
    if not DEVICE_TOKEN:
        # 未配置 token 则跳过认证（开发模式）
        return True, ""

    # 尝试 Authorization header
    auth_header = req.headers.get("Authorization", "")
    if auth_header.startswith("Bearer "):
        token = auth_header[7:]
        if _token_match(token, DEVICE_TOKEN):
            return True, ""
        return False, "invalid bearer token"

    # 尝试 X-Device-Token header
    device_token = req.headers.get("X-Device-Token", "")
    if device_token:
        if _token_match(device_token, DEVICE_TOKEN):
            return True, ""
        return False, "invalid device token"

    return False, "missing authentication"


def init_auth(app):
    """注册 request_id 分配和认证相关的 before_request 钩子。

    request_id 分配必须在认证检查之前执行，确保 401 路径也有 request_id。
    Flask before_request 钩子按注册顺序执行，所以这里先注册 request_id，再注册 auth。
    """

    @app.before_request
    def assign_request_id():
        """为每个请求生成唯一 request_id（最早执行的钩子）。"""
        g.request_id = uuid.uuid4().hex
        logger.info(f"[{g.request_id}] {request.method} {request.path} 开始")

    @app.before_request
    def check_auth():
        # 健康检查不需要认证
        if request.path == "/health":
            return None

        is_valid, reason = verify_request(request)
        if not is_valid:
            rid = g.request_id
            logger.warning(f"[{rid}] 认证失败: {reason}")
            from flask import jsonify
            resp = jsonify({"code": 40101, "message": "unauthorized", "request_id": rid})
            resp.status_code = 401
            resp.headers["X-Request-Id"] = rid
            return resp
