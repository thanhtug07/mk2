import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import address_list_audit as audit  # noqa: E402


class AddressAuditTests(unittest.TestCase):
    def test_classifies_plain_addresses_without_claiming_liveness(self):
        results = audit.audit_lines(["user@example.com\n", "bad-address\n"])
        self.assertEqual([item.status for item in results], ["FORMAT_OK_NOT_VERIFIED", "INVALID_FORMAT"])

    def test_rejects_extra_fields_without_retaining_values(self):
        secret_line = "user@example.com:private-secret\n"
        result = audit.audit_lines([secret_line])[0]
        self.assertEqual(result.status, "REJECTED_EXTRA_FIELDS")
        self.assertFalse(hasattr(result, "value"))
        self.assertFalse(hasattr(result, "address"))

    def test_detects_case_insensitive_duplicates(self):
        results = audit.audit_lines(["User@example.com\n", "user@EXAMPLE.com\n"])
        self.assertEqual([item.status for item in results], ["FORMAT_OK_NOT_VERIFIED", "DUPLICATE"])

    def test_redacted_report_contains_only_line_and_status(self):
        results = audit.audit_lines(["private@example.com:secret\n", "ok@example.com\n"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "audit.csv"
            audit.write_report(path, results)
            with path.open(encoding="utf-8", newline="") as source:
                rows = list(csv.reader(source))
            report_text = path.read_text(encoding="utf-8")
        self.assertEqual(rows[0], ["line_number", "status"])
        self.assertNotIn("private@example.com", report_text)
        self.assertNotIn("secret", report_text)

    def test_ignores_blank_lines_and_comments(self):
        results = audit.audit_lines(["\n", "# sample list\n", "ok@example.com\n"])
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0].line_number, 3)


if __name__ == "__main__":
    unittest.main(verbosity=2)
