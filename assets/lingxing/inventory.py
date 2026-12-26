"""Read Scan and Pack's index rows via the Lingxing ERP browser session.

The login and FBA inventory flow follows the shipping workbench's
shipment_browser_login.py and UI/ui/lingxing_web_inventory.py.
"""

import argparse
import json
import os
from pathlib import Path
import re
import sys
from time import monotonic
from urllib.parse import urlsplit

try:
    from playwright.sync_api import Error as BrowserError, sync_playwright
    import yaml
except ImportError:
    HAS_REQUIREMENTS = False
else:
    HAS_REQUIREMENTS = True


ERP_ORIGIN = "https://erp.lingxing.com"
ERP_HOME = f"{ERP_ORIGIN}/erp/home"
INVENTORY_PATH = "/api/storage/fbaLists"
PAGE_SIZE = 100
LOGIN_TIMEOUT_SECONDS = 120
REQUEST_TIMEOUT_MS = 30_000
SESSION_HEADERS = (
    "auth-token", "x-ak-company-id", "x-ak-env-key", "x-ak-uid", "x-ak-version", "x-ak-zid",
)
ACCOUNT_TAB = re.compile(r"^(账号登录|Account Login)$", re.I)
LOGIN_BUTTON = re.compile(r"^(登\s*录|Log\s*in)$", re.I)


class InventoryError(ValueError):
    """A user-facing error without session or account data."""


def _progress(message):
    sys.stderr.buffer.write(f"INDEX_STATUS {message}\n".encode("utf-8"))
    sys.stderr.flush()


def _read_credentials(config_path):
    if not config_path.is_absolute():
        raise InventoryError("请选择领星配置文件的完整路径。")
    try:
        config = yaml.safe_load(config_path.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeError, yaml.YAMLError):
        raise InventoryError("无法读取选定的领星配置文件，请检查位置和 YAML 格式。") from None
    account = config.get("lingxing") if isinstance(config, dict) else None
    if isinstance(account, dict):
        username = account.get("username")
        password = account.get("password")
        if isinstance(username, str) and username.strip() and isinstance(password, str) and password.strip():
            return username.strip(), password
    raise InventoryError("所选配置没有可用的领星网页账号和密码。请先在工作台保存账号配置。")


def _is_erp_url(url):
    parsed = urlsplit(url)
    return parsed.scheme == "https" and parsed.netloc.lower() in ("erp.lingxing.com", "erp.lingxing.com:443")


def _is_login_page(url):
    return _is_erp_url(url) and urlsplit(url).path.rstrip("/") == "/login"


def _fill_login_form(page, credentials):
    username = page.locator('input[name="account"]').filter(visible=True)
    if not username.count():
        account_tab = page.get_by_text(ACCOUNT_TAB).filter(visible=True)
        if _is_login_page(page.url) and account_tab.count() == 1:
            account_tab.click(timeout=3000)
            username.wait_for(timeout=4000)
    password = page.locator('input[name="pwd"][type="password"]').filter(visible=True)
    if not _is_login_page(page.url) or username.count() != 1 or password.count() != 1:
        return
    username.fill(credentials[0], timeout=4000)
    if not _is_login_page(page.url):
        return
    password.fill(credentials[1], timeout=4000)

    challenge = page.get_by_placeholder("输入验证码", exact=True).filter(visible=True)
    agreement = page.locator('input[name="agreeTerm"][type="checkbox"]').filter(visible=True)
    if challenge.count() or (agreement.count() == 1 and not agreement.is_checked()):
        return
    submit = page.get_by_role("button", name=LOGIN_BUTTON).filter(visible=True)
    if _is_login_page(page.url) and submit.count() == 1 and submit.is_enabled():
        submit.click(timeout=4000)


def _login(page, credentials):
    headers = {}

    def capture(request):
        if not _is_erp_url(request.url) or not urlsplit(request.url).path.startswith("/api/"):
            return
        observed = request.headers
        if observed.get("auth-token", "").strip():
            headers.update({key: observed[key] for key in SESSION_HEADERS if key in observed})

    page.on("request", capture)
    try:
        page.goto(ERP_HOME, wait_until="domcontentloaded", timeout=REQUEST_TIMEOUT_MS)
        password = page.locator('input[name="pwd"][type="password"]').filter(visible=True)
        account_tab = page.get_by_text(ACCOUNT_TAB).filter(visible=True)
        attempted = False
        deadline = monotonic() + LOGIN_TIMEOUT_SECONDS
        while monotonic() < deadline:
            if headers and _is_erp_url(page.url) and urlsplit(page.url).path.startswith("/erp/"):
                return headers
            if not attempted and _is_login_page(page.url) and (password.count() or account_tab.count()):
                attempted = True
                try:
                    _fill_login_form(page, credentials)
                except BrowserError:
                    # Form errors can contain the filled value. Keep them out of the output.
                    pass
                _progress("如果领星要求确认协议、登录或完成验证，请在打开的浏览器中操作。")
            page.wait_for_timeout(250)
        if _is_login_page(page.url):
            raise InventoryError("领星网页登录未完成。请检查保存的账号和密码，再重试并完成网页验证。")
        raise InventoryError("领星未返回可用的登录会话。请确认网页账号可访问领星 ERP 后重试。")
    finally:
        page.remove_listener("request", capture)


def _launch_browser(playwright):
    for channel in ("chrome", "msedge"):
        try:
            return playwright.chromium.launch(channel=channel, headless=False)
        except BrowserError:
            continue
    raise InventoryError("无法打开 Chrome 或 Edge。请确认已安装可用的浏览器后重试。")


def _text(value):
    return str(value).strip() if isinstance(value, (str, int)) else ""


def _read_inventory_page(api, headers, offset):
    response = api.post(
        f"{ERP_ORIGIN}{INVENTORY_PATH}",
        headers={**headers, "origin": ERP_ORIGIN, "referer": ERP_HOME},
        data={
            "cid": "", "bid": "", "attribute": "", "asin_principal": "",
            "search_field": "parent_asin", "search_value": "", "is_cost_page": 0,
            "status": "1,0", "senior_search_list": "[]", "offset": offset, "length": PAGE_SIZE,
            "fulfillment_channel_type": "FBA", "is_hide_zero_stock": "0",
            "is_parant_asin_merge": "0", "req_time_sequence": f"{INVENTORY_PATH}$$2",
        },
        max_redirects=0,
        timeout=REQUEST_TIMEOUT_MS,
    )
    try:
        if response.status in (401, 403) or 300 <= response.status < 400:
            raise InventoryError("领星会话已失效或无权读取 FBA 库存，请核对账号权限后重试。")
        if not response.ok:
            raise InventoryError(f"领星库存读取失败（HTTP {response.status}），请稍后重试。")
        try:
            result = response.json()
        except ValueError:
            raise InventoryError("领星库存返回了无法读取的数据，请确认网页已正常登录。") from None
    finally:
        response.dispose()
    if not isinstance(result, dict) or _text(result.get("code")) not in {"0", "1", "200"}:
        raise InventoryError("领星未返回库存数据，请核对网页账号的 FBA 库存权限。")
    total = _text(result.get("total"))
    rows = result.get("list")
    if not isinstance(rows, list) or not total.isascii() or not total.isdigit() or len(total) > 12:
        raise InventoryError("领星库存返回的分页格式有变化，请重试。")
    return int(total), rows


def _read_inventory(api, headers):
    offset = 0
    expected = None
    listings = []
    seen = set()
    required_fields = {"seller_sku", "asin", "fnsku"}
    while expected is None or offset < expected:
        total, rows = _read_inventory_page(api, headers, offset)
        if expected is None:
            expected = total
        if total != expected or len(rows) > PAGE_SIZE or offset + len(rows) > expected or (not rows and offset < expected):
            raise InventoryError("领星库存分页不完整或读取期间发生变化，请重新更新。")
        for row in rows:
            if not isinstance(row, dict) or not required_fields <= row.keys():
                raise InventoryError("领星库存缺少 MSKU、ASIN 或 FNSKU 字段，请核对库存页面。")
            msku, asin, fnsku = (_text(row[key]) for key in ("seller_sku", "asin", "fnsku"))
            shop = _text(row.get("sid"))
            row_id = _text(row.get("unique_id")) or _text(row.get("id"))
            identity = (shop, row_id, msku, asin, fnsku)
            if identity in seen:
                raise InventoryError("领星库存翻页返回了重复记录，请重新更新。")
            seen.add(identity)
            if msku and asin and fnsku and _text(row.get("is_delete")) in {"", "0", "False"}:
                listings.append({
                    "fnsku": fnsku,
                    "seller_sku": msku,
                    "sku": _text(row.get("sku")),
                    "asin": asin,
                    "title": _text(row.get("name")) or _text(row.get("product_name")),
                    "seller": _text(row.get("seller_name")),
                    "image_url": _text(row.get("small_image_url")),
                })
        offset += len(rows)
        if rows:
            _progress(f"已读取领星库存 {offset}/{expected} 条。")
    if not listings:
        raise InventoryError("领星库存未返回同时包含 MSKU、ASIN 和 FNSKU 的可用记录。")
    return listings


def fetch_inventory(config_path):
    if not HAS_REQUIREMENTS:
        raise InventoryError("所选 Python 缺少 Playwright 或 PyYAML，请选择刷仓库自带的 Python 或已安装依赖的环境。")
    credentials = _read_credentials(config_path)

    # This worker is short-lived. Disable driver debugging to keep session data out of logs.
    os.environ.pop("DEBUG", None)
    os.environ.pop("PWDEBUG", None)
    _progress("正在打开领星网页登录。")
    try:
        with sync_playwright() as playwright:
            browser = _launch_browser(playwright)
            try:
                context = browser.new_context(accept_downloads=False, locale="zh-CN")
                headers = _login(context.new_page(), credentials)
                _progress("网页登录已完成，正在读取领星 FBA 库存。")
                return _read_inventory(context.request, headers)
            finally:
                browser.close()
    except BrowserError:
        raise InventoryError("无法访问领星网页或读取库存。请检查网络并保持浏览器打开直至更新完成。") from None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", required=True, type=Path)
    arguments = parser.parse_args()
    try:
        result = {"ok": True, "rows": fetch_inventory(arguments.config)}
    except InventoryError as error:
        result = {"ok": False, "error": str(error)}
    sys.stdout.buffer.write((json.dumps(result, ensure_ascii=False) + "\n").encode("utf-8"))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
