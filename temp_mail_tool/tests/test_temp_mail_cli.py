import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import temp_mail_cli as cli  # noqa: E402


class CodeExtractionTests(unittest.TestCase):
    def test_extracts_keyword_code_before_other_numbers(self):
        self.assertEqual(cli.extract_codes("OTP: 876543 followed by order 123456"), ["876543", "123456"])

    def test_extracts_vietnamese_code_from_html(self):
        self.assertEqual(cli.extract_codes("<p>Mã xác minh của bạn là <b>904217</b></p>"), ["904217"])

    def test_deduplicates_and_limits_results(self):
        text = "Code 1111; OTP 2222; ref 1111; " + " ".join(str(3000 + n) for n in range(12))
        result = cli.extract_codes(text)
        self.assertEqual(result[:2], ["1111", "2222"])
        self.assertLessEqual(len(result), 10)

    def test_html_entities_are_decoded(self):
        self.assertIn("A & B", cli.strip_html("<p>A &amp; B</p>"))


class ProviderTests(unittest.TestCase):
    def test_one_sec_mail_creation(self):
        with patch.object(cli, "request_json", return_value=["testbox@1secmail.com"]):
            session = cli.OneSecMailProvider().create()
        self.assertEqual(session["address"], "testbox@1secmail.com")
        self.assertEqual(session["provider"], "1secmail")

    def test_guerrilla_uses_api_host_and_session_token_fallback(self):
        provider = cli.GuerrillaProvider()
        with patch.object(cli, "request_json", return_value={"email_addr": "test@guerrillamail.com", "sid_token": "session-token"}) as request:
            session = provider.create()
        self.assertEqual(session["cookie"], "PHPSESSID=session-token")
        self.assertTrue(request.call_args.args[0].startswith("https://api.guerrillamail.com/"))

    def test_guerrilla_requests_include_sid_token_and_cookie(self):
        provider = cli.GuerrillaProvider()
        session = {"address": "test@example.test", "cookie": "PHPSESSID=cookie", "sid_token": "sid-123"}
        with patch.object(cli, "request_json", return_value={"list": []}) as request:
            self.assertEqual(provider.list_messages(session), [])
        self.assertIn("sid_token=sid-123", request.call_args.args[0])
        self.assertEqual(request.call_args.kwargs["headers"]["Cookie"], "PHPSESSID=cookie")

    def test_mailtm_account_and_token_flow(self):
        provider = cli.MailTmProvider()
        with patch.object(
            cli,
            "request_json",
            side_effect=[
                {"hydra:member": [{"domain": "mail.test", "isActive": True, "isPrivate": False}]},
                {},
                {"token": "runtime-token"},
            ],
        ) as request:
            session = provider.create()
        self.assertTrue(session["address"].endswith("@mail.test"))
        self.assertEqual(session["_token"], "runtime-token")
        self.assertEqual(request.call_count, 3)
        self.assertTrue(request.call_args_list[1].kwargs["payload"]["password"].startswith("Tm!"))

    def test_session_file_does_not_persist_runtime_token(self):
        session = {
            "version": 1,
            "provider": "mailtm",
            "address": "tmp@example.test",
            "password": "not-printed",
            "_token": "short-lived-bearer-token",
        }
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "session.json"
            cli.save_session(path, session)
            stored = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(stored["password"], "not-printed")
            self.assertNotIn("_token", stored)
            self.assertNotIn("short-lived-bearer-token", path.read_text(encoding="utf-8"))
            self.assertEqual(cli.load_session(path, "mailtm")["address"], "tmp@example.test")

    def test_address_validation(self):
        with self.assertRaises(ValueError):
            cli.split_address("not-an-email")


class ScraperTests(unittest.TestCase):
    def test_scraper_fetches_full_message_and_deduplicates(self):
        class FakeProvider:
            def list_messages(self, _session):
                return [{"id": "m1", "from": "sender@example.test", "subject": "Sign in", "date": "now", "excerpt": ""}]

            def fetch_message(self, _session, _message):
                return {"text": "Your verification code is 451239", "html": "", "subject": "Sign in", "from": "sender@example.test"}

        provider = FakeProvider()
        session = {"address": "temp@example.test"}
        seen = set()
        events = cli.scrape_new_messages(provider, session, seen)
        self.assertEqual(events[0]["codes"], ["451239"])
        self.assertEqual(events[0]["body"], "Your verification code is 451239")
        self.assertEqual(cli.scrape_new_messages(provider, session, seen), [])

    def test_scraper_extracts_codes_from_html_only(self):
        class FakeProvider:
            def list_messages(self, _session):
                return [{"id": "m2", "from": "", "subject": "", "date": "", "excerpt": ""}]

            def fetch_message(self, _session, _message):
                return {"text": "", "html": "<b>Use code 774411</b>", "subject": "", "from": ""}

        event = cli.scrape_new_messages(FakeProvider(), {"address": "tmp@example.test"}, set())[0]
        self.assertEqual(event["codes"], ["774411"])
        self.assertEqual(event["body"], "Use code 774411")

    def test_scraper_retries_temporary_fetch_failure(self):
        class FakeProvider:
            calls = 0

            def list_messages(self, _session):
                return [{"id": "m3", "from": "", "subject": "", "date": "", "excerpt": ""}]

            def fetch_message(self, _session, _message):
                self.calls += 1
                if self.calls < 3:
                    raise cli.ApiError("temporary network error")
                return {"text": "OTP: 319875", "html": "", "subject": "", "from": ""}

        provider = FakeProvider()
        seen = set()
        attempts = {}
        self.assertEqual(cli.scrape_new_messages(provider, {}, seen, attempts), [])
        self.assertNotIn("m3", seen)
        self.assertEqual(cli.scrape_new_messages(provider, {}, seen, attempts), [])
        event = cli.scrape_new_messages(provider, {}, seen, attempts)[0]
        self.assertEqual(event["codes"], ["319875"])
        self.assertIn("m3", seen)


class CliTests(unittest.TestCase):
    def test_jsonl_starts_with_mailbox_event(self):
        class FakeProvider:
            def create(self):
                return {"version": 1, "provider": "1secmail", "address": "auto@1secmail.com"}

            def resume(self, _session):
                return None

            def list_messages(self, _session):
                return []

        output = io.StringIO()
        with patch.object(cli, "provider_for", return_value=FakeProvider()), contextlib.redirect_stdout(output):
            result = cli.main(["--provider", "1secmail", "--once", "--jsonl"])
        self.assertEqual(result, 0)
        first_line = json.loads(output.getvalue().splitlines()[0])
        self.assertEqual(first_line["type"], "mailbox")
        self.assertEqual(first_line["address"], "auto@1secmail.com")


if __name__ == "__main__":
    unittest.main(verbosity=2)
