#!/usr/bin/env python3
"""Offline syntax audit for a file containing one email address per line.

This utility never connects to mail providers and never attempts authentication.
Lines containing additional fields (for example email:password) are rejected
without printing or writing their contents. Its results describe syntax only;
they do not indicate whether a mailbox exists or can receive mail.

Usage:
  python tools/address_list_audit.py Email.txt
  python tools/address_list_audit.py addresses.txt --report address-audit.csv
"""
from __future__ import annotations

import argparse
import csv
from dataclasses import dataclass
from pathlib import Path
import re
import sys
from typing import Iterable

# Deliberately accepts a practical ASCII mailbox subset, not every RFC 5322 form.
_LOCAL_RE = re.compile(r"^[A-Z0-9.!#$%&'*+/=?^_`{|}~-]+$", re.IGNORECASE)
_DOMAIN_LABEL_RE = re.compile(r"^[A-Z0-9](?:[A-Z0-9-]{0,61}[A-Z0-9])?$", re.IGNORECASE)
_EXTRA_FIELD_RE = re.compile(r"[\t|;,]")


@dataclass(frozen=True)
class AuditResult:
    line_number: int
    status: str


def is_plain_email(value: str) -> bool:
    if not value or len(value) > 254 or value.count("@") != 1:
        return False
    local, domain = value.rsplit("@", 1)
    if not local or len(local) > 64 or not domain or not _LOCAL_RE.fullmatch(local):
        return False
    if local.startswith(".") or local.endswith(".") or ".." in local:
        return False
    labels = domain.split(".")
    if len(labels) < 2 or any(not _DOMAIN_LABEL_RE.fullmatch(label) for label in labels):
        return False
    return len(labels[-1]) >= 2


def audit_lines(lines: Iterable[str]) -> list[AuditResult]:
    results: list[AuditResult] = []
    seen: set[str] = set()
    for number, raw in enumerate(lines, start=1):
        value = raw.strip()
        if not value or value.startswith("#"):
            continue
        if _EXTRA_FIELD_RE.search(value) or ":" in value or any(char.isspace() for char in value):
            status = "REJECTED_EXTRA_FIELDS"
        elif not is_plain_email(value):
            status = "INVALID_FORMAT"
        else:
            key = value.casefold()
            if key in seen:
                status = "DUPLICATE"
            else:
                seen.add(key)
                status = "FORMAT_OK_NOT_VERIFIED"
        results.append(AuditResult(number, status))
    return results


def write_report(path: Path, results: Iterable[AuditResult]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="") as output:
        writer = csv.writer(output)
        writer.writerow(("line_number", "status"))
        for result in results:
            # The report intentionally omits addresses and all original fields.
            writer.writerow((result.line_number, result.status))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Offline email-format audit; no login or network checks.")
    parser.add_argument("file", type=Path, help="UTF-8 text file with one plain email address per line")
    parser.add_argument("--report", type=Path, help="Optional CSV with line numbers/statuses only; no email values")
    args = parser.parse_args(argv)
    try:
        with args.file.open("r", encoding="utf-8-sig", errors="replace") as source:
            results = audit_lines(source)
        if args.report:
            write_report(args.report, results)
        counts: dict[str, int] = {}
        for result in results:
            counts[result.status] = counts.get(result.status, 0) + 1
        print(f"Non-empty data lines: {len(results)}")
        for status in ("FORMAT_OK_NOT_VERIFIED", "INVALID_FORMAT", "DUPLICATE", "REJECTED_EXTRA_FIELDS"):
            print(f"{status}: {counts.get(status, 0)}")
        print("Mailbox live/dead status: NOT CHECKED (offline syntax audit only)")
        if args.report:
            print(f"Redacted report: {args.report}")
        return 0
    except OSError as exc:
        print(f"[error] Cannot read/write file: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
