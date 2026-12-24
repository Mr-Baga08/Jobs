"""The Plane connector against a small stand-in server."""
import json, os, re, threading, unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from support import OK_TEST, Jobs, Repo, project

ITEM = "/api/v1/workspaces/team/work-items/SHOP-12/"
COMMENTS = "/api/v1/workspaces/team/projects/p1/work-items/i1/comments/"


class StandIn(BaseHTTPRequestHandler):
    """Hands out comments one per page, and can save a comment without ever confirming it."""

    def do_GET(self):
        path, _, query = self.path.partition("?")
        if path == ITEM:
            return self.answer(200, {"id": "i1", "project": "p1"})
        if path == "/api/v1/workspaces/team/projects/":
            return self.answer(200, {"results": [{"id": "p1"}]})
        if path != COMMENTS:
            return self.answer(404, {})
        page = int(re.search(r"cursor=1%3A(\d+)", query).group(1)) if "cursor" in query else 0
        comments = self.server.comments
        self.answer(200, {"results": comments[page:page + 1], "next_cursor": f"1:{page + 1}:0",
                          "next_page_results": page + 1 < len(comments)})

    def do_POST(self):
        self.server.comments.append(self.body() | {"id": f"c{len(self.server.comments)}"})
        if self.server.lose_reply:
            self.server.lose_reply = False
            return self.close_connection
        self.answer(201, {})

    def do_PATCH(self):
        known = {f"{COMMENTS}{entry['id']}/": entry for entry in self.server.comments}
        known[self.path].update(self.body())
        self.answer(200, {})

    def body(self):
        return json.loads(self.rfile.read(int(self.headers["Content-Length"])))

    def answer(self, status, content):
        self.server.answers += 1
        status = 302 if self.server.redirect else status if self.headers["X-API-Key"] == "key" else 401
        self.send_response(status)
        if status == 302:
            self.send_header("Location", self.server.redirect)
        self.end_headers()
        self.wfile.write(json.dumps(content).encode())

    def log_message(self, *_):
        pass


class PlaneTests(unittest.TestCase):
    def setUp(self):
        self.server = HTTPServer(("127.0.0.1", 0), StandIn)
        self.server.comments = [{"id": f"c{n}", "comment_html": "a person wrote this"} for n in range(3)]
        self.server.lose_reply, self.server.redirect, self.server.answers = False, None, 0
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.repo, self.j = Repo(), Jobs()
        for cleanup in (self.server.server_close, self.server.shutdown, self.repo.close, self.j.close):
            self.addCleanup(cleanup)
        self.url = f"http://127.0.0.1:{self.server.server_port}"
        self.settings()
        project(self.j, self.repo, checks=[])
        self.runs = [self.j.check("proj", self.repo.commit({"a.txt": text}))[1]["run_id"] for text in ("1<2", "2")]

    def settings(self, text=None, mode=0o600, key="key"):
        path = Path(self.j.scratch, "person/.config/jobs/plane.env")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text or f"# Plane\nPLANE_BASE_URL='{self.url}/'\nPLANE_WORKSPACE_SLUG=team\nPLANE_API_KEY={key}\n")
        path.chmod(mode)
    def show(self, run, item="SHOP-12", code=0, problem=""):
        got, out, err = self.j.cli("plane", str(run), item, env={"HOME": str(Path(self.j.scratch, "person"))})
        self.assertEqual(got, code, out + err)
        self.assertIn(problem, err)
        return out + err
    def ours(self):
        return [entry for entry in self.server.comments if entry.get("external_source") == "jobs"]

    def test_showing_a_run_again_updates_its_one_comment(self):
        for run in (self.runs[0], self.runs[1], self.runs[0]):
            self.show(run)
        self.assertEqual(len(self.ours()), 2)
        self.assertEqual(len(self.server.comments), 5)
        self.assertIn(f"Jobs run {self.runs[0]}: STALE", self.ours()[0]["comment_html"])
    def test_a_lost_reply_does_not_lead_to_a_second_comment(self):
        self.server.lose_reply = True
        self.show(self.runs[0], code=2, problem="may or may not")
        self.show(self.runs[0])
        self.assertEqual(len(self.ours()), 1)
    def test_problems_are_reported_without_the_key(self):
        self.settings(key="wrong-key")
        self.assertNotIn("wrong-key", self.show(self.runs[0], code=2, problem="401"))
        for item in ("SHOP", "../SHOP-12", "SHOP-12/comments"):
            self.show(self.runs[0], item, code=2, problem="not a work item")
    def test_a_redirect_is_not_followed(self):
        self.server.redirect = self.url + ITEM
        self.show(self.runs[0], code=2, problem="302")
        self.assertEqual(self.server.answers, 1)
    def test_settings_must_be_private_complete_and_encrypted_on_the_way(self):
        good = "PLANE_BASE_URL=https://plane.test\nPLANE_WORKSPACE_SLUG=team\nPLANE_API_KEY=a=b\n"
        for text, mode, problem in ((good, 0o640, "chmod 600"), (good.replace("a=b", ""), 0o600, "no PLANE_API_KEY"),
                                    (good.replace("https", "http"), 0o600, "https"),
                                    (good.replace("https://", "http://localhost.evil."), 0o600, "https")):
            self.settings(text, mode)
            self.show(self.runs[0], code=2, problem=problem)


if __name__ == "__main__":
    unittest.main()
