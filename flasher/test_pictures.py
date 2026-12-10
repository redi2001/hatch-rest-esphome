"""The product pictures in dashboard.html are exactly the files in img/ (img/embed.py puts them there)."""
import base64
from pathlib import Path
import re
import unittest

HERE = Path(__file__).resolve().parent


class Pictures(unittest.TestCase):
    def test_the_page_carries_the_files_in_img(self):
        page = (HERE / "dashboard.html").read_text(encoding="utf-8")
        embedded = dict(re.findall(r"^  '([a-z-]+)': 'data:image/jpeg;base64,([A-Za-z0-9+/=]+)',$", page, flags=re.M))
        self.assertEqual(set(embedded), {"rest-plus", "rest"})
        for key, name in (("rest-plus", "hatch-rest-plus.jpg"), ("rest", "hatch-rest.jpg")):
            with self.subTest(picture=name):
                self.assertEqual(base64.b64decode(embedded[key]), (HERE / "img" / name).read_bytes())


if __name__ == "__main__":
    unittest.main()
