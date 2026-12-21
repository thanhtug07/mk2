#!/usr/bin/env python3
"""Convenience entrypoint that starts the temp-mail scraper in watch mode."""
import sys

from temp_mail_cli import main


if __name__ == "__main__":
    arguments = sys.argv[1:]
    if "--watch" not in arguments and "--once" not in arguments:
        arguments.append("--watch")
    raise SystemExit(main(arguments))
