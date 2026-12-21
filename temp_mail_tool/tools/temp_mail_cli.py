#!/usr/bin/env python3
"""
Temp Mail CLI — same APIs as the C++ exe, runnable anywhere (incl. Linux).
Useful for testing providers without building the Windows app.

Usage:
  python temp_mail_cli.py --provider guerrilla --new
  python temp_mail_cli.py --provider oneseccmail --new
  python temp_mail_cli.py --provider mailtm --new
  python temp_mail_cli.py --provider guerrilla --address foo@guerrillamailblock.com --watch

No third-party deps (stdlib only). Python 3.8+.
"""
import argparse
import http.cookiejar
import json
import re
import secrets
import sys
import time
import urllib.parse
import urllib.request

UA = "TempMailTool/1.0 (CLI)"


def http_get(url, headers=None, cookie_jar=None):
    req = urllib.request.Request(url, headers={"User-Agent": UA, **(headers or {})})
    if cookie_jar is not None:
        opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cookie_jar))
        with opener.open(req, timeout=15) as resp:
            return resp.status, resp.read().decode("utf-8", errors="replace")
    with urllib.request.urlopen(req, timeout=15) as resp:
        return resp.status, resp.read().decode("utf-8", errors="replace")


def http_post_json(url, payload, headers=None):
    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(
        url, data=data, method="POST",
        headers={"User-Agent": UA, "Content-Type": "application/json", **(headers or {})},
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        return resp.status, resp.read().decode("utf-8", errors="replace")


# ---------- Guerrilla ----------
def guerrilla_new():
    jar = http.cookiejar.CookieJar()
    url = "https://www.guerrillamail.com/ajax.php?f=get_email_address&ip=127.0.0.1&agent=TempMailTool&lang=en"
    status, body = http_get(url, cookie_jar=jar)
    data = json.loads(body)
    addr = data["email_addr"]
    print(f"Address: {addr}")
    print(f"Session cookie: {jar}")
    return addr, jar


def guerrilla_list(jar):
    url = "https://www.guerrillamail.com/ajax.php?f=check_email&ip=127.0.0.1&agent=TempMailTool&seq=0"
    status, body = http_get(url, cookie_jar=jar)
    data = json.loads(body)
    return data.get("list", [])


def guerrilla_fetch(jar, mail_id):
    url = f"https://www.guerrillamail.com/ajax.php?f=fetch_email&ip=127.0.0.1&agent=TempMailTool&email_id={urllib.parse.quote(str(mail_id))}"
    status, body = http_get(url, cookie_jar=jar)
    return json.loads(body)


# ---------- 1secmail ----------
def oneseccmail_new():
    url = "https://www.1secmail.com/api/v1/?action=genRandomMailbox&count=1"
    status, body = http_get(url)
    addrs = json.loads(body)
    addr = addrs[0]
    print(f"Address: {addr}")
    return addr


def oneseccmail_list(addr):
    login, domain = addr.split("@", 1)
    url = f"https://www.1secmail.com/api/v1/?action=getMessages&login={urllib.parse.quote(login)}&domain={urllib.parse.quote(domain)}"
    status, body = http_get(url)
    return json.loads(body)


def oneseccmail_fetch(addr, msg_id):
    login, domain = addr.split("@", 1)
    url = f"https://www.1secmail.com/api/v1/?action=readMessage&login={urllib.parse.quote(login)}&domain={urllib.parse.quote(domain)}&id={msg_id}"
    status, body = http_get(url)
    return json.loads(body)


# ---------- mail.tm ----------
def mailtm_new():
    status, body = http_get("https://api.mail.tm/domains")
    domains = json.loads(body)["hydra:member"]
    domain = domains[0]["domain"]
    login = "user" + secrets.token_hex(4)
    password = "Tmp!" + secrets.token_hex(5)
    address = f"{login}@{domain}"
    http_post_json("https://api.mail.tm/accounts", {"address": address, "password": password})
    status, body = http_post_json("https://api.mail.tm/token", {"address": address, "password": password})
    token = json.loads(body)["token"]
    print(f"Address: {address}")
    print(f"Password: {password}")
    print(f"Token: {token[:20]}...")
    return address, token


def mailtm_list(token):
    status, body = http_get("https://api.mail.tm/messages", headers={"Authorization": f"Bearer {token}"})
    return json.loads(body)["hydra:member"]


def mailtm_fetch(token, msg_id):
    status, body = http_get(f"https://api.mail.tm/messages/{msg_id}", headers={"Authorization": f"Bearer {token}"})
    return json.loads(body)


# ---------- code extraction (mirrors C++) ----------
def extract_codes(text):
    seen = []
    for m in re.finditer(r"(?i)(?:verification\s+code|verify\s+code|security\s+code|confirmation\s+code|otp|code|pin)\s*(?:is|:|=)?\s*[:#]?\s*(\d{4,8})", text):
        c = m.group(1)
        if c not in seen:
            seen.append(c)
    for m in re.finditer(r"\b(\d{4,8})\b", text):
        c = m.group(1)
        if c not in seen:
            seen.append(c)
    return seen[:10]


def main():
    ap = argparse.ArgumentParser(description="Temp Mail CLI")
    ap.add_argument("--provider", choices=["guerrilla", "oneseccmail", "mailtm"], default="guerrilla")
    ap.add_argument("--new", action="store_true", help="Create a new address")
    ap.add_argument("--address", help="Existing address (for oneseccmail/guerrilla watch)")
    ap.add_argument("--watch", action="store_true", help="Poll inbox every 3s")
    args = ap.parse_args()

    if args.provider == "guerrilla":
        if args.new or not args.address:
            addr, jar = guerrilla_new()
        else:
            # guerrilla needs session cookie; without it we create a new one
            print("Note: Guerrilla is session-based; creating a fresh session.")
            addr, jar = guerrilla_new()
        if args.watch:
            print("Watching inbox (Ctrl+C to stop)...")
            seen_ids = set()
            try:
                while True:
                    msgs = guerrilla_list(jar)
                    for m in msgs:
                        mid = str(m.get("mail_id", ""))
                        if mid not in seen_ids:
                            seen_ids.add(mid)
                            print(f"\n[{m.get('mail_date','')}] From: {m.get('mail_from','')} Subject: {m.get('mail_subject','')}")
                            print(f"Excerpt: {m.get('mail_excerpt','')}")
                            full = guerrilla_fetch(jar, mid)
                            body = full.get("mail_body", "") or full.get("body", "")
                            codes = extract_codes(body or m.get("mail_excerpt", ""))
                            if codes:
                                print(f"Codes: {codes}")
                    time.sleep(3)
            except KeyboardInterrupt:
                print("\nStopped.")
        else:
            msgs = guerrilla_list(jar)
            print(f"Inbox: {len(msgs)} message(s)")
            for m in msgs:
                print(f" - {m.get('mail_from','')} | {m.get('mail_subject','')} | {m.get('mail_date','')}")

    elif args.provider == "oneseccmail":
        if args.new or not args.address:
            addr = oneseccmail_new()
        else:
            addr = args.address
        if args.watch:
            print("Watching inbox (Ctrl+C to stop)...")
            seen_ids = set()
            try:
                while True:
                    msgs = oneseccmail_list(addr)
                    for m in msgs:
                        mid = str(m.get("id", ""))
                        if mid not in seen_ids:
                            seen_ids.add(mid)
                            print(f"\n[{m.get('date','')}] From: {m.get('from','')} Subject: {m.get('subject','')}")
                            full = oneseccmail_fetch(addr, mid)
                            body = full.get("textBody", "")
                            codes = extract_codes(body)
                            if codes:
                                print(f"Codes: {codes}")
                    time.sleep(3)
            except KeyboardInterrupt:
                print("\nStopped.")
        else:
            msgs = oneseccmail_list(addr)
            print(f"Inbox: {len(msgs)} message(s)")
            for m in msgs:
                print(f" - {m.get('from','')} | {m.get('subject','')} | {m.get('date','')}")

    elif args.provider == "mailtm":
        if args.new:
            addr, token = mailtm_new()
        else:
            print("mail.tm needs the token from --new; run with --new first.")
            return
        if args.watch:
            print("Watching inbox (Ctrl+C to stop)...")
            seen_ids = set()
            try:
                while True:
                    msgs = mailtm_list(token)
                    for m in msgs:
                        mid = m.get("id", "")
                        if mid not in seen_ids:
                            seen_ids.add(mid)
                            print(f"\nFrom: {m.get('from',{}).get('address','')} Subject: {m.get('subject','')}")
                            print(f"Intro: {m.get('intro','')}")
                            full = mailtm_fetch(token, mid)
                            body = full.get("text", "")
                            codes = extract_codes(body or m.get("intro", ""))
                            if codes:
                                print(f"Codes: {codes}")
                    time.sleep(3)
            except KeyboardInterrupt:
                print("\nStopped.")
        else:
            msgs = mailtm_list(token)
            print(f"Inbox: {len(msgs)} message(s)")
            for m in msgs:
                print(f" - {m.get('from',{}).get('address','')} | {m.get('subject','')}")


if __name__ == "__main__":
    main()
