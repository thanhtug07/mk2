#!/usr/bin/env python3
"""Temporary-mail inbox scraper and verification-code watcher.

Examples:
  python tools/temp_mail_cli.py --provider guerrilla --new --watch
  python tools/temp_mail_cli.py --provider 1secmail --new --watch --copy-code
  python tools/temp_mail_cli.py --provider mailtm --new --watch --session-file mail-session.json
  python tools/temp_mail_cli.py --provider 1secmail --address name@domain.example --once

Python 3.10+; standard library only. The public inbox services are temporary
and shared: do not use these addresses for sensitive accounts or private mail.
"""
from __future__ import annotations

import argparse
import html
import http.cookiejar
from html.parser import HTMLParser
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Callable, Iterable

UA = "TempMailTool/1.1"
REQUEST_TIMEOUT = 20
POLL_INTERVAL_DEFAULT = 5
MAX_POLL_INTERVAL = 300
GUERRILLA_API = "https://api.guerrillamail.com/ajax.php"
ONESEC_API = "https://www.1secmail.com/api/v1/"
MAILTM_API = "https://api.mail.tm"


class ApiError(RuntimeError):
    """A network, HTTP, or unexpected API response error."""


def request_json(
    url: str,
    *,
    method: str = "GET",
    payload: dict[str, Any] | None = None,
    headers: dict[str, str] | None = None,
    opener: Any | None = None,
) -> Any:
    request_headers = {"User-Agent": UA, "Accept": "application/json", **(headers or {})}
    data = None
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        request_headers.setdefault("Content-Type", "application/json")
    req = urllib.request.Request(url, data=data, headers=request_headers, method=method)
    open_request: Callable[..., Any] = opener.open if opener is not None else urllib.request.urlopen
    try:
        with open_request(req, timeout=REQUEST_TIMEOUT) as response:
            raw = response.read().decode("utf-8", errors="replace")
            status = getattr(response, "status", 200)
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8", errors="replace")
        detail = raw[:500].replace("\n", " ").strip()
        suffix = f": {detail}" if detail else ""
        raise ApiError(f"HTTP {exc.code} for {urllib.parse.urlparse(url).path}{suffix}") from exc
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        reason = getattr(exc, "reason", exc)
        raise ApiError(f"Network error for {urllib.parse.urlparse(url).netloc}: {reason}") from exc

    if not 200 <= int(status) < 300:
        detail = raw[:500].replace("\n", " ").strip()
        suffix = f": {detail}" if detail else ""
        raise ApiError(f"HTTP {status} for {urllib.parse.urlparse(url).path}{suffix}")
    if not raw.strip():
        return {}
    try:
        return json.loads(raw)
    except json.JSONDecodeError as exc:
        preview = raw[:160].replace("\n", " ").strip()
        raise ApiError(f"Invalid JSON from {urllib.parse.urlparse(url).netloc}: {preview}") from exc


def query_url(base: str, **params: Any) -> str:
    return base + "?" + urllib.parse.urlencode(params)


def cookie_header(jar: Any) -> str:
    return "; ".join(f"{cookie.name}={cookie.value}" for cookie in jar)


def split_address(address: str) -> tuple[str, str]:
    login, separator, domain = address.strip().partition("@")
    if not separator or not login or not domain or " " in address:
        raise ValueError("Invalid email address; expected local-part@domain")
    return login, domain


class GuerrillaProvider:
    name = "guerrilla"

    def __init__(self) -> None:
        self.jar = http.cookiejar.CookieJar()
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(self.jar))

    @staticmethod
    def _url(function: str, **params: Any) -> str:
        return query_url(
            GUERRILLA_API,
            f=function,
            ip="127.0.0.1",
            agent="TempMailTool",
            **params,
        )

    def create(self) -> dict[str, Any]:
        data = request_json(self._url("get_email_address", lang="en"), opener=self.opener)
        address = data.get("email_addr") if isinstance(data, dict) else None
        if not address:
            raise ApiError("Guerrilla Mail response did not include email_addr")
        cookie = cookie_header(self.jar)
        token = str(data.get("sid_token", ""))
        if not cookie and token:
            cookie = f"PHPSESSID={token}"
        if not cookie:
            raise ApiError("Guerrilla Mail did not return a session cookie; cannot poll this address")
        return {"version": 1, "provider": self.name, "address": address, "cookie": cookie, "sid_token": token}

    def resume(self, session: dict[str, Any]) -> None:
        cookie = str(session.get("cookie", ""))
        if not cookie:
            raise ValueError("Saved Guerrilla session is missing its session cookie")

    def _get(self, session: dict[str, Any], function: str, **params: Any) -> Any:
        if session.get("sid_token"):
            params["sid_token"] = str(session["sid_token"])
        return request_json(
            self._url(function, **params),
            headers={"Cookie": str(session["cookie"])},
        )

    def list_messages(self, session: dict[str, Any]) -> list[dict[str, Any]]:
        data = self._get(session, "get_email_list", offset=0, seq=0)
        items = data.get("list", []) if isinstance(data, dict) else []
        if not isinstance(items, list):
            raise ApiError("Unexpected Guerrilla Mail inbox response")
        return [
            {
                "id": str(item.get("mail_id", "")),
                "from": str(item.get("mail_from", "")),
                "subject": str(item.get("mail_subject", "")),
                "date": str(item.get("mail_date", "")),
                "excerpt": str(item.get("mail_excerpt", "")),
                "raw": item,
            }
            for item in items
            if isinstance(item, dict)
        ]

    def fetch_message(self, session: dict[str, Any], message: dict[str, Any]) -> dict[str, Any]:
        data = self._get(session, "fetch_email", email_id=message["id"])
        if not isinstance(data, dict):
            raise ApiError("Unexpected Guerrilla Mail message response")
        text_body = str(data.get("mail_body") or data.get("body") or "")
        html_body = str(data.get("mail_body_html") or data.get("html") or "")
        if not html_body and "<" in text_body and ">" in text_body:
            html_body = text_body
            text_body = strip_html(text_body)
        return {
            "text": text_body,
            "html": html_body,
            "subject": str(data.get("mail_subject") or message.get("subject", "")),
            "from": str(data.get("mail_from") or message.get("from", "")),
        }


class OneSecMailProvider:
    name = "1secmail"

    def create(self) -> dict[str, Any]:
        data = request_json(query_url(ONESEC_API, action="genRandomMailbox", count=1))
        if not isinstance(data, list) or not data or not isinstance(data[0], str):
            raise ApiError("1secmail did not return an address")
        split_address(data[0])
        return {"version": 1, "provider": self.name, "address": data[0]}

    def resume(self, session: dict[str, Any]) -> None:
        split_address(str(session.get("address", "")))

    @staticmethod
    def _query(action: str, address: str, **extra: Any) -> str:
        login, domain = split_address(address)
        return query_url(ONESEC_API, action=action, login=login, domain=domain, **extra)

    def list_messages(self, session: dict[str, Any]) -> list[dict[str, Any]]:
        data = request_json(self._query("getMessages", str(session["address"])))
        if not isinstance(data, list):
            raise ApiError("Unexpected 1secmail inbox response")
        return [
            {
                "id": str(item.get("id", "")),
                "from": str(item.get("from", "")),
                "subject": str(item.get("subject", "")),
                "date": str(item.get("date", "")),
                "excerpt": "",
                "raw": item,
            }
            for item in data
            if isinstance(item, dict)
        ]

    def fetch_message(self, session: dict[str, Any], message: dict[str, Any]) -> dict[str, Any]:
        data = request_json(self._query("readMessage", str(session["address"]), id=message["id"]))
        if not isinstance(data, dict):
            raise ApiError("Unexpected 1secmail message response")
        return {
            "text": str(data.get("textBody") or ""),
            "html": html_field(data.get("htmlBody")),
            "subject": str(data.get("subject") or message.get("subject", "")),
            "from": str(data.get("from") or message.get("from", "")),
        }


class MailTmProvider:
    name = "mailtm"

    def create(self) -> dict[str, Any]:
        data = request_json(f"{MAILTM_API}/domains")
        domains = data.get("hydra:member", []) if isinstance(data, dict) else []
        candidates = [
            item for item in domains
            if isinstance(item, dict)
            and item.get("domain")
            and item.get("isActive", True)
            and not item.get("isPrivate", False)
        ]
        if not candidates:
            raise ApiError("mail.tm returned no active public domains")
        last_error: ApiError | None = None
        for _ in range(3):
            domain = str(secrets.choice(candidates)["domain"])
            address = f"tm{secrets.token_hex(6)}@{domain}"
            password = f"Tm!{secrets.token_urlsafe(18)}a9"
            try:
                request_json(f"{MAILTM_API}/accounts", method="POST", payload={"address": address, "password": password})
                session = {"version": 1, "provider": self.name, "address": address, "password": password}
                session["_token"] = self._login(session)
                return session
            except ApiError as exc:
                last_error = exc
                # A generated address collision is rare; try another one only for conflicts.
                if "HTTP 422" not in str(exc) and "HTTP 409" not in str(exc):
                    raise
        raise last_error or ApiError("Could not create a mail.tm account")

    def _login(self, session: dict[str, Any]) -> str:
        address = str(session.get("address", ""))
        password = str(session.get("password", ""))
        if not address or not password:
            raise ValueError("Saved mail.tm session needs both address and password")
        data = request_json(f"{MAILTM_API}/token", method="POST", payload={"address": address, "password": password})
        token = data.get("token") if isinstance(data, dict) else None
        if not token:
            raise ApiError("mail.tm token response did not include token")
        return str(token)

    def resume(self, session: dict[str, Any]) -> None:
        # Login now to fail early; the token is intentionally kept in memory only.
        session["_token"] = self._login(session)

    def _token(self, session: dict[str, Any]) -> str:
        token = session.get("_token")
        if not token:
            session["_token"] = self._login(session)
            token = session["_token"]
        return str(token)

    def list_messages(self, session: dict[str, Any]) -> list[dict[str, Any]]:
        data = request_json(
            f"{MAILTM_API}/messages",
            headers={"Authorization": f"Bearer {self._token(session)}"},
        )
        items = data.get("hydra:member", []) if isinstance(data, dict) else []
        if not isinstance(items, list):
            raise ApiError("Unexpected mail.tm inbox response")
        return [
            {
                "id": str(item.get("id", "")),
                "from": str((item.get("from") or {}).get("address", "")),
                "subject": str(item.get("subject", "")),
                "date": str(item.get("createdAt", "")),
                "excerpt": str(item.get("intro", "")),
                "raw": item,
            }
            for item in items
            if isinstance(item, dict)
        ]

    def fetch_message(self, session: dict[str, Any], message: dict[str, Any]) -> dict[str, Any]:
        data = request_json(
            f"{MAILTM_API}/messages/{urllib.parse.quote(message['id'], safe='')}",
            headers={"Authorization": f"Bearer {self._token(session)}"},
        )
        if not isinstance(data, dict):
            raise ApiError("Unexpected mail.tm message response")
        return {
            "text": str(data.get("text") or ""),
            "html": html_field(data.get("html")),
            "subject": str(data.get("subject") or message.get("subject", "")),
            "from": str((data.get("from") or {}).get("address", message.get("from", ""))),
        }


def html_field(value: Any) -> str:
    if isinstance(value, list):
        return "\n".join(str(item) for item in value)
    if value is None:
        return ""
    return str(value)


class _TextOnly(HTMLParser):
    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.parts: list[str] = []

    def handle_data(self, data: str) -> None:
        if data:
            self.parts.append(data)


def strip_html(value: str) -> str:
    parser = _TextOnly()
    try:
        parser.feed(value)
        parser.close()
        return html.unescape(" ".join(parser.parts))
    except Exception:
        return html.unescape(re.sub(r"<[^>]*>", " ", value))


_KEYWORD_CODE = re.compile(
    r"(?:verification\s+code|verify\s+code|security\s+code|confirmation\s+code|"
    r"one[\s-]?time\s+(?:code|password|passcode)|m[aã]\s*(?:x[aá]c\s*minh|otp)|"
    r"otp|pin|code)\D{0,32}(\d{4,8})",
    re.IGNORECASE,
)
_STANDALONE_CODE = re.compile(r"(?<!\d)(\d{4,8})(?!\d)")


def extract_codes(text: str) -> list[str]:
    plain = strip_html(text)
    found: list[str] = []
    for pattern in (_KEYWORD_CODE, _STANDALONE_CODE):
        for match in pattern.finditer(plain):
            code = match.group(1)
            if code not in found:
                found.append(code)
    return found[:10]


def provider_for(name: str) -> Any:
    providers = {
        "guerrilla": GuerrillaProvider,
        "1secmail": OneSecMailProvider,
        "mailtm": MailTmProvider,
    }
    try:
        return providers[name]()
    except KeyError as exc:
        raise ValueError(f"Unsupported provider: {name}") from exc


def normalize_provider(value: str) -> str:
    aliases = {"oneseccmail": "1secmail", "one-sec-mail": "1secmail", "mail.tm": "mailtm"}
    return aliases.get(value.lower(), value.lower())


def load_session(path: Path, expected_provider: str) -> dict[str, Any]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError as exc:
        raise ValueError(f"Session file not found: {path}") from exc
    except (OSError, json.JSONDecodeError) as exc:
        raise ValueError(f"Cannot read session file {path}: {exc}") from exc
    if not isinstance(data, dict) or data.get("provider") != expected_provider:
        raise ValueError(f"Session file provider does not match {expected_provider}")
    return data


def save_session(path: Path, session: dict[str, Any]) -> None:
    path = path.expanduser()
    path.parent.mkdir(parents=True, exist_ok=True)
    # Never persist the short-lived bearer token; mail.tm can re-authenticate with
    # the password. Runtime-only fields start with an underscore.
    saved = {key: value for key, value in session.items() if not key.startswith("_")}
    fd, temp_name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as output:
            json.dump(saved, output, ensure_ascii=False, indent=2)
            output.write("\n")
        try:
            os.chmod(temp_name, 0o600)
        except OSError:
            pass  # Windows uses the user's account ACL instead of POSIX mode bits.
        os.replace(temp_name, path)
    except Exception:
        try:
            os.unlink(temp_name)
        except OSError:
            pass
        raise


def message_text(summary: dict[str, Any], full: dict[str, Any] | None) -> str:
    parts = [
        str(summary.get("subject", "")),
        str(summary.get("excerpt", "")),
    ]
    if full:
        parts.extend([str(full.get("subject", "")), str(full.get("text", "")), str(full.get("html", ""))])
    return "\n".join(part for part in parts if part)


def scrape_new_messages(
    provider: Any,
    session: dict[str, Any],
    seen_ids: set[str],
    failed_attempts: dict[str, int] | None = None,
) -> list[dict[str, Any]]:
    """Fetch full content for unseen IDs; retry transient body-fetch errors up to 3 polls."""
    events: list[dict[str, Any]] = []
    attempts_by_id = failed_attempts if failed_attempts is not None else {}
    attempted_fetches = 0
    for summary in provider.list_messages(session):
        if attempted_fetches >= 5:
            break  # stay below public API rate limits; remaining IDs are handled next poll
        message_id = str(summary.get("id", ""))
        if not message_id or message_id in seen_ids:
            continue
        attempted_fetches += 1
        full: dict[str, Any] | None = None
        fetch_error = ""
        try:
            full = provider.fetch_message(session, summary)
        except ApiError as exc:
            tries = attempts_by_id.get(message_id, 0) + 1
            attempts_by_id[message_id] = tries
            if tries < 3:
                continue
            fetch_error = str(exc)
        seen_ids.add(message_id)
        attempts_by_id.pop(message_id, None)
        text = message_text(summary, full)
        codes = extract_codes(text)
        event = {
            "type": "email",
            "id": message_id,
            "address": str(session.get("address", "")),
            "from": str((full or {}).get("from") or summary.get("from", "")),
            "subject": str((full or {}).get("subject") or summary.get("subject", "")),
            "date": str(summary.get("date", "")),
            "excerpt": str(summary.get("excerpt", "")),
            "codes": codes,
        }
        if full:
            event["body"] = str(full.get("text") or strip_html(str(full.get("html", ""))))
        if fetch_error:
            event["fetch_error"] = fetch_error
        events.append(event)
    return events


def copy_to_clipboard(text: str) -> bool:
    if not text:
        return False
    commands: list[list[str]] = []
    if os.name == "nt":
        commands = [["clip.exe"]]
    elif sys.platform == "darwin":
        commands = [["pbcopy"]]
    else:
        if shutil.which("wl-copy"):
            commands.append(["wl-copy"])
        if shutil.which("xclip"):
            commands.append(["xclip", "-selection", "clipboard"])
    for command in commands:
        try:
            result = subprocess.run(command, input=text, text=True, capture_output=True, timeout=5, check=False)
            if result.returncode == 0:
                return True
        except (OSError, subprocess.SubprocessError):
            continue
    return False


def emit_event(event: dict[str, Any], *, jsonl: bool, output: Any | None, show_body: bool) -> None:
    serialized = dict(event)
    if not show_body:
        serialized.pop("body", None)
    if output is not None:
        output.write(json.dumps(serialized, ensure_ascii=False) + "\n")
        output.flush()
    if jsonl:
        print(json.dumps(serialized, ensure_ascii=False), flush=True)
        return
    print(f"\n[{event.get('date', '')}] {event.get('from') or '(unknown sender)'}")
    print(f"Subject: {event.get('subject') or '(no subject)'}")
    if event.get("excerpt"):
        print(f"Preview: {event['excerpt']}")
    if event.get("codes"):
        print("Code(s): " + ", ".join(event["codes"]))
    if event.get("fetch_error"):
        print(f"Full message fetch failed: {event['fetch_error']}")
    if show_body and event.get("body"):
        print("--- body ---")
        print(event["body"])
        print("------------")


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Create a disposable mailbox, monitor incoming mail, and extract verification codes automatically."
    )
    parser.add_argument(
        "--provider",
        type=normalize_provider,
        choices=("guerrilla", "1secmail", "mailtm"),
        default="guerrilla",
        help="API provider (aliases: oneseccmail, mail.tm)",
    )
    parser.add_argument("--new", action="store_true", help="Always create a fresh address")
    parser.add_argument("--address", help="Existing 1secmail address (Guerrilla/mail.tm need a saved session)")
    parser.add_argument("--session-file", type=Path, help="Save/load mailbox session so the watcher can resume later")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--watch", action="store_true", help="Keep polling until Ctrl+C or --timeout")
    mode.add_argument("--once", action="store_true", help="Check inbox one time and exit (default)")
    parser.add_argument("--interval", type=int, default=POLL_INTERVAL_DEFAULT, help="Polling interval in seconds (2-300, default: 5)")
    parser.add_argument("--timeout", type=int, default=0, help="Stop watch after this many seconds (0 = no limit)")
    parser.add_argument("--copy-code", action="store_true", help="Copy the first detected code to the clipboard")
    parser.add_argument("--show-body", action="store_true", help="Print the full text body of each new email")
    parser.add_argument("--jsonl", action="store_true", help="Print each event as one JSON line")
    parser.add_argument("--output", type=Path, help="Append events as JSONL to this file")
    return parser


def main(argv: Iterable[str] | None = None) -> int:
    parser = make_parser()
    args = parser.parse_args(argv)
    if not 2 <= args.interval <= MAX_POLL_INTERVAL:
        parser.error("--interval must be from 2 to 300 seconds")
    if args.timeout < 0:
        parser.error("--timeout cannot be negative")

    provider_name = args.provider
    provider = provider_for(provider_name)
    session: dict[str, Any]
    try:
        if args.new:
            if args.address:
                raise ValueError("Do not combine --new with --address")
            session = provider.create()
        elif args.session_file and args.session_file.expanduser().is_file():
            if args.address:
                raise ValueError("Use either --address or --session-file, not both")
            session = load_session(args.session_file, provider_name)
            provider.resume(session)
        elif args.address:
            if provider_name != "1secmail":
                raise ValueError("--address only works with 1secmail; use --session-file for a resumable session")
            session = {"version": 1, "provider": provider_name, "address": args.address}
            provider.resume(session)
        else:
            session = provider.create()

        if args.session_file:
            save_session(args.session_file, session)

        output = None
        try:
            if args.output:
                args.output.expanduser().parent.mkdir(parents=True, exist_ok=True)
                output = args.output.expanduser().open("a", encoding="utf-8", newline="\n")
            mailbox_event = {
                "type": "mailbox",
                "provider": provider_name,
                "address": str(session["address"]),
            }
            if output is not None:
                output.write(json.dumps(mailbox_event, ensure_ascii=False) + "\n")
                output.flush()
            if args.jsonl:
                print(json.dumps(mailbox_event, ensure_ascii=False), flush=True)
            else:
                print(f"Address: {session['address']}")
                if args.session_file:
                    print(f"Session saved: {args.session_file.expanduser()}")
                if args.watch:
                    print(f"Watching inbox every {args.interval}s; press Ctrl+C to stop.")

            seen_ids: set[str] = set()
            failed_attempts: dict[str, int] = {}
            started = time.monotonic()
            consecutive_errors = 0
            while True:
                try:
                    events = scrape_new_messages(provider, session, seen_ids, failed_attempts)
                    consecutive_errors = 0
                    for event in events:
                        emit_event(event, jsonl=args.jsonl, output=output, show_body=args.show_body)
                        if args.copy_code and event["codes"]:
                            copied = copy_to_clipboard(event["codes"][0])
                            if not args.jsonl:
                                print("Copied first code to clipboard." if copied else "Clipboard unavailable; code printed above.")
                except ApiError as exc:
                    consecutive_errors += 1
                    if args.jsonl:
                        print(json.dumps({"type": "error", "error": str(exc)}, ensure_ascii=False), file=sys.stderr)
                    else:
                        print(f"[poll error] {exc}", file=sys.stderr)

                if not args.watch:
                    break
                if args.timeout and time.monotonic() - started >= args.timeout:
                    break
                # Back off on repeated failures without ever exceeding the user interval by much.
                sleep_for = min(args.interval * min(2 ** max(consecutive_errors - 1, 0), 4), MAX_POLL_INTERVAL)
                if args.timeout:
                    remaining = args.timeout - (time.monotonic() - started)
                    if remaining <= 0:
                        break
                    sleep_for = min(sleep_for, remaining)
                time.sleep(sleep_for)
        finally:
            if output is not None:
                output.close()
    except (ApiError, OSError, ValueError) as exc:
        print(f"[error] {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        if not args.jsonl:
            print("\nStopped.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
