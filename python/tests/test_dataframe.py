import unittest
import onyx

class TestOnyxDataFrame(unittest.TestCase):
    def test_basic_sql_generation(self):
        df = onyx.DataFrame("telemetry")
        q = df.select("device_id", "latency_us").filter("temperature > 50.0").limit(5)
        self.assertEqual(
            q.to_sql(),
            "SELECT device_id, latency_us FROM telemetry WHERE temperature > 50.0 LIMIT 5;"
        )

    def test_chained_filters_keep_both_conditions_and_group_or(self):
        base = onyx.DataFrame("events")
        either = base.filter("severity = 5 OR priority = 1")
        combined = either.filter("active = 1")
        self.assertEqual(
            combined.to_sql(),
            "SELECT * FROM events WHERE (severity = 5 OR priority = 1) AND (active = 1);",
        )
        self.assertEqual(either.to_sql(), "SELECT * FROM events WHERE severity = 5 OR priority = 1;")
        self.assertEqual(base.to_sql(), "SELECT * FROM events;")

    def test_invalid_row_limits_fail_before_generating_query_text(self):
        df = onyx.DataFrame("events")
        for value in (False, True, 2.5, "5", None):
            with self.subTest(value=value), self.assertRaises(TypeError):
                df.limit(value)
        for value in (-1, 1 << 63):
            with self.subTest(value=value), self.assertRaises(ValueError):
                df.limit(value)
        self.assertEqual(df.limit(0).to_sql(), "SELECT * FROM events LIMIT 0;")
        self.assertIn("LIMIT 9223372036854775807;", df.limit((1 << 63) - 1).to_sql())
        self.assertEqual(df.to_sql(), "SELECT * FROM events;")

    def test_default_select_all(self):
        df = onyx.DataFrame("events")
        self.assertEqual(df.to_sql(), "SELECT * FROM events;")

    def test_immutability_on_clone(self):
        base = onyx.DataFrame("sensors")
        filtered = base.filter("val > 10")
        self.assertNotEqual(base.to_sql(), filtered.to_sql())
        self.assertEqual(base.to_sql(), "SELECT * FROM sensors;")
        self.assertEqual(filtered.to_sql(), "SELECT * FROM sensors WHERE val > 10;")

if __name__ == "__main__":
    unittest.main()
