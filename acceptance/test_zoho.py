"""Signing in with a company Zoho account, against a stand-in for Zoho on this computer."""
import base64, hashlib, http.client, json, re, socket, threading, time, unittest, urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from support import Jobs, PageServer

PUBLIC = "https://jobs.example.test"
BEHIND = {"X-Forwarded-Proto": "https"}  # what the web server on this computer adds


def part(data):
    return base64.urlsafe_b64encode(json.dumps(data).encode()).rstrip(b"=").decode()


class StandIn(BaseHTTPRequestHandler):
    """Zoho's token server: hands out the claims the test chose, and keeps what it was sent."""
    def do_POST(self):
        self.server.sent = urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode())
        token = part({"alg": "none"}) + "." + part(self.server.claims) + ".signature"
        body = json.dumps({"id_token": token, "access_token": "x"}).encode()
        self.send_response(200)
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *_):
        pass


class ZohoTests(PageServer, unittest.TestCase):
    def setUp(self):
        self.zoho = HTTPServer(("127.0.0.1", 0), StandIn)
        self.zoho.sent = None
        threading.Thread(target=self.zoho.serve_forever, daemon=True).start()
        self.addCleanup(self.zoho.server_close)
        self.addCleanup(self.zoho.shutdown)
        self.server_address = f"http://127.0.0.1:{self.zoho.server_port}"
        self.jobs = Jobs()
        self.addCleanup(self.jobs.close)
        self.prepare()
        Path(self.jobs.home).mkdir(parents=True, exist_ok=True)
        Path(self.jobs.home, "page-public-address").write_text(PUBLIC + "\n")
        self.server = None
        self.open({"JOBS_ZOHO_STAND_IN": self.server_address})
        self.claims({})

    def open(self, env):
        self.start(env, "--listen", "127.0.0.2", "--for", "127.0.0.3")
        self.password = Path(self.jobs.home, "page-password").read_text().strip()
    def claims(self, changed):
        self.zoho.claims = {"iss": self.server_address.split("//")[1], "aud": "client-1", "exp": int(time.time()) + 600,
                            "email": "Anil.Kumar@EXAMPLE.com", "email_verified": True} | changed
    def fetch(self, path, cookie="", form=None, headers=BEHIND, sender="127.0.0.1", password=None):
        connection = http.client.HTTPConnection("127.0.0.2", self.port, timeout=10, source_address=(sender, 0))
        sent = dict(headers, **({"Cookie": cookie} if cookie else {}))
        if password:
            sent["Authorization"] = "Basic " + base64.b64encode(f"jobs:{password}".encode()).decode()
        if form is not None:
            sent["Origin"] = f"http://127.0.0.2:{self.port}"
        try:
            connection.request("GET" if form is None else "POST", path, None if form is None else urllib.parse.urlencode(form), sent)
            reply = connection.getresponse()
            return reply.status, reply.read().decode(), reply.headers
        finally:
            connection.close()
    def set_up_zoho(self):
        said = self.fetch("/zoho", form={"client": "client-1", "secret": "s3cret", "domains": "example.com example.org"}, headers={},
                          sender="127.0.0.3", password=self.password)[1]
        self.assertIn("Saved. People with a verified address at example.com example.org can now sign in", said)
    def begin(self):
        status, _, headers = self.fetch("/auth/zoho")
        self.assertEqual(status, 302)
        location = urllib.parse.urlparse(headers["Location"])
        return dict(urllib.parse.parse_qsl(location.query)), headers["Set-Cookie"].split(";")[0], location
    def callback(self, query, cookie, server=None):
        query = {"code": "c1", "location": "us", "accounts-server": server or self.server_address} | query
        return self.fetch("/auth/zoho/callback?" + urllib.parse.urlencode(query), cookie)

    def test_the_settings_keep_the_secret_and_show_the_addresses_to_register(self):
        page = self.fetch("/", headers={}, sender="127.0.0.3", password=self.password)[1]
        self.assertIn(f"<code>{PUBLIC}/auth/zoho/callback</code>", page)
        self.set_up_zoho()
        settings = Path(self.home, ".config/jobs/zoho.env")
        self.assertEqual(oct(settings.stat().st_mode & 0o777), "0o600")
        page = self.fetch("/", headers={}, sender="127.0.0.3", password=self.password)[1]
        self.assertNotIn("s3cret", page)
        self.assertIn("saved; type a new one to change it", page)
        self.fetch("/zoho", form={"client": "client-1", "secret": "", "domains": "example.com"}, headers={}, sender="127.0.0.3", password=self.password)
        self.assertIn("ZOHO_CLIENT_SECRET=s3cret", settings.read_text())

    def test_a_company_address_signs_in_with_no_projects(self):
        self.assertNotIn("/auth/zoho", self.fetch("/")[1])  # not set up yet
        self.set_up_zoho()
        self.assertIn('href="/auth/zoho"', self.fetch("/")[1])
        self.assertNotIn("/auth/zoho", self.fetch("/", headers={}, sender="127.0.0.4")[1])  # never offered over plain http
        query, cookie, location = self.begin()
        self.assertEqual(location.path, "/oauth/v2/auth")
        self.assertEqual((query["client_id"], query["redirect_uri"], query["scope"]), ("client-1", PUBLIC + "/auth/zoho/callback", "openid email profile"))
        status, said, headers = self.callback({"state": query["state"]}, cookie)
        self.assertEqual(status, 200, said)
        verifier = self.zoho.sent["code_verifier"][0]
        challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
        self.assertEqual((challenge, self.zoho.sent["client_secret"][0]), (query["code_challenge"], "s3cret"))
        signed_in = headers["Set-Cookie"].split(";")[0]
        page = self.fetch("/", signed_in)[1]
        self.assertIn("Signed in as anil-kumar", page)
        self.assertIn("You have no projects", page)
        self.assertIn("anil-kumar", self.jobs.cli("people", env={"HOME": str(self.home)})[1])
        query, cookie, _ = self.begin()
        self.callback({"state": query["state"]}, cookie)
        self.assertEqual(self.jobs.cli("people", env={"HOME": str(self.home)})[1].count("anil-kumar"), 1)  # the same person again
        self.assertEqual(self.jobs.cli("revoke", "anil-kumar", env={"HOME": str(self.home)})[0], 0)
        self.assertEqual(self.fetch("/", signed_in)[0], 403)
        self.claims({"email": "anil.kumar@example.org"})  # a name somebody used before is never handed to another person
        query, cookie, _ = self.begin()
        self.callback({"state": query["state"]}, cookie)
        self.assertIn("anil-kumar-2", self.jobs.cli("people", env={"HOME": str(self.home)})[1])

    def test_everything_else_is_refused(self):
        self.set_up_zoho()
        query, cookie, _ = self.begin()
        self.assertEqual(self.callback({"state": "0" * 32}, cookie)[0], 403)
        self.assertEqual(self.callback({"state": query["state"]}, "")[0], 403)
        self.assertEqual(self.callback({"state": query["state"]}, cookie, server="https://accounts.evil.example")[0], 403)
        for wrong in ({"email": "anil@gmail.com"}, {"email": "anil@example.com.evil.example"}, {"email_verified": False}, {"aud": "another-app"},
                      {"exp": int(time.time()) - 5}, {"iss": "accounts.zoho.com"}):
            self.claims(wrong)
            status, page, _ = self.callback({"state": query["state"]}, cookie)
            self.assertEqual(status, 403, wrong)
            self.assertNotIn("Set-Cookie: jobs=", page)
        self.assertEqual(self.jobs.cli("people", env={"HOME": str(self.home)})[1], "")
        self.assertEqual(self.fetch("/auth/zoho", headers={})[0], 404)  # only at the https address


if __name__ == "__main__":
    unittest.main()
