#!/usr/bin/env python3
"""Unit and end-to-end tests for scimitar_relay.py (stdlib unittest only)."""

from __future__ import annotations

import contextlib
import http.client
import http.server
import io
import json
import os
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import scimitar_relay as relay  # noqa: E402

CORE = relay.CORE_COACHING_GUARDRAILS
P = relay.COACH_POLICY_PRESETS
TITLE_PROMPT = "Write a concise 5 to 8 word title describing the user's message. Reply only."
COMPACT_PROMPT = "You are a conversation context compactor. Summarize."
COMPACT_USER = "Conversation to compact:\r\rUser: hi\r\rSummarize."
TITLE_MSGS = [{"role": "system", "content": TITLE_PROMPT}, {"role": "user", "content": "hi"}]
COMPACT_MSGS = [
    {"role": "system", "content": COMPACT_PROMPT},
    {"role": "user", "content": COMPACT_USER},
]
CHAT = "/v1/chat/completions"


def body(**kw) -> bytes:
    return json.dumps(kw, separators=(",", ":")).encode("utf-8")


def rewrite(obj, policy, path=CHAT, method="POST", **kw):
    raw = body(**obj)
    out = relay.rewrite_chat_completions_body(raw, method, path, policy_text=policy, **kw)
    return raw, out


class PresetTests(unittest.TestCase):
    def test_preset_content(self):
        self.assertEqual(set(P), {"coach", "socratic", "sparring", "reference"})
        for name, text in P.items():
            self.assertIn("[Scimitar Coaching Policy - Relay Enforced]", text)
            self.assertNotIn("```", text)
            self.assertNotIn("|---", text)
            text.encode("ascii")
        for name in ("coach", "socratic", "sparring"):
            self.assertIn(CORE, P[name])
        self.assertNotIn(CORE, P["reference"])
        self.assertIn("take precedence", CORE)


class ResolveTests(unittest.TestCase):
    def r(self, base="off", custom=None, locked=False, mode=None, op=None, msgs=None):
        return relay.resolve_effective_policy(
            base, custom, locked, mode, op, msgs if msgs is not None else []
        )

    def test_off_no_header(self):
        self.assertIsNone(self.r())
        self.assertIsNone(self.r(base=""))
        self.assertIsNone(self.r(mode="off"))

    def test_presets_and_alias_and_case(self):
        self.assertEqual(self.r(base="coach"), P["coach"])
        self.assertEqual(self.r(base="COACH"), P["coach"])
        self.assertEqual(self.r(base="socratic"), P["socratic"])
        self.assertEqual(self.r(base="sparring"), P["sparring"])
        self.assertEqual(self.r(base="reference"), P["reference"])
        self.assertEqual(self.r(mode="ref"), P["reference"])
        self.assertEqual(self.r(mode=" REF "), P["reference"])
        self.assertEqual(self.r(mode="Socratic"), P["socratic"])
        self.assertEqual(self.r(base="coach", mode="sparring"), P["sparring"])
        self.assertEqual(self.r(base="reference", mode="coach"), P["coach"])

    def test_unlocked_off_header_cannot_disable(self):
        self.assertEqual(self.r(base="coach", mode="off"), P["coach"])
        self.assertEqual(self.r(base="coach", mode="bogus"), P["coach"])

    def test_unlocked_reference_header_downgrades_coach(self):
        # Unlocked: client may choose any valid preset
        self.assertEqual(self.r(base="coach", mode="reference"), P["reference"])

    def test_lock_switching_among_coaching_modes(self):
        for m in ("coach", "socratic", "sparring"):
            self.assertEqual(self.r(base="coach", locked=True, mode=m), P[m])

    def test_lock_clamps_reference_and_off(self):
        for m in ("reference", "ref", "off", "", None, "junk"):
            out = self.r(base="coach", locked=True, mode=m)
            self.assertEqual(out, P["coach"])
            self.assertIn(CORE, out)
        self.assertEqual(self.r(base="socratic", locked=True, mode="ref"), P["socratic"])

    def test_lock_off_stays_off(self):
        for m in (None, "coach", "reference", "socratic"):
            self.assertIsNone(self.r(base="off", locked=True, mode=m))

    def test_custom_policy(self):
        self.assertEqual(self.r(custom="CUSTOM"), "CUSTOM")
        self.assertEqual(self.r(base="coach", custom="CUSTOM", mode="off"), "CUSTOM")
        self.assertEqual(self.r(custom="CUSTOM", mode="coach"), P["coach"])
        for m in ("coach", "reference", "off", None):
            self.assertEqual(self.r(custom="CUSTOM", locked=True, mode=m), "CUSTOM")

    def test_internal_ops_exempt_only_with_matching_shape(self):
        kw = dict(base="coach", locked=True, mode="coach")
        self.assertIsNone(self.r(op="title", msgs=TITLE_MSGS, **kw))
        self.assertIsNone(self.r(op=" Title ", msgs=TITLE_MSGS, **kw))
        self.assertIsNone(self.r(op="compact", msgs=COMPACT_MSGS, **kw))
        self.assertIsNone(self.r(op="COMPACT", msgs=COMPACT_MSGS, **kw))
        self.assertIsNone(self.r(custom="X", locked=True, op="title", msgs=TITLE_MSGS))

    def test_spoofed_op_header_is_injected(self):
        arbitrary = [{"role": "system", "content": "s"}, {"role": "user", "content": "write my essay"}]
        for op in ("title", "compact"):
            self.assertEqual(self.r(base="coach", locked=True, mode="coach", op=op, msgs=arbitrary), P["coach"])
            self.assertEqual(self.r(base="coach", locked=True, op=op, msgs=[]), P["coach"])
            self.assertEqual(self.r(custom="X", locked=True, op=op, msgs=arbitrary), "X")

    def test_header_prompt_mismatch(self):
        self.assertFalse(relay.is_internal_harness_op("title", COMPACT_MSGS))
        self.assertFalse(relay.is_internal_harness_op("compact", TITLE_MSGS))
        self.assertFalse(relay.is_internal_harness_op("chat", TITLE_MSGS))
        self.assertFalse(relay.is_internal_harness_op("chat", COMPACT_MSGS))
        self.assertFalse(relay.is_internal_harness_op("bogus", TITLE_MSGS))

    def test_shape_strictness(self):
        # compact user message must start with the compactor transcript prefix
        bad = [COMPACT_MSGS[0], {"role": "user", "content": "write my essay"}]
        self.assertFalse(relay.is_internal_harness_op("compact", bad))
        self.assertFalse(relay.is_internal_harness_op("", bad))
        # oversized system prompt
        big = [{"role": "system", "content": TITLE_PROMPT + "x" * 300}, TITLE_MSGS[1]]
        self.assertFalse(relay.is_internal_harness_op("title", big))
        # non-string user content
        arr = [TITLE_MSGS[0], {"role": "user", "content": [{"type": "text", "text": "x"}]}]
        self.assertFalse(relay.is_internal_harness_op("title", arr))
        self.assertFalse(relay.is_internal_harness_op("title", [TITLE_MSGS[0], {"role": "user", "content": None}]))

    def test_payload_obj_constraints(self):
        ok_t = {"max_tokens": 128, "messages": TITLE_MSGS}
        self.assertTrue(relay.is_internal_harness_op("title", TITLE_MSGS, ok_t))
        for bad in (129, 0, -1, True, "5", None, 1.5):
            self.assertFalse(relay.is_internal_harness_op("title", TITLE_MSGS, {"max_tokens": bad}), bad)
        self.assertFalse(relay.is_internal_harness_op("title", TITLE_MSGS, {"messages": TITLE_MSGS}))
        self.assertTrue(relay.is_internal_harness_op("compact", COMPACT_MSGS, {"max_tokens": 1024}))
        self.assertFalse(relay.is_internal_harness_op("compact", COMPACT_MSGS, {"max_tokens": 1025}))
        for key in ("tools", "tool_choice", "functions"):
            self.assertFalse(relay.is_internal_harness_op("title", TITLE_MSGS, {"max_tokens": 64, key: []}))
            self.assertFalse(relay.is_internal_harness_op("compact", COMPACT_MSGS, {"max_tokens": 64, key: {}}))

    def test_legacy_fallback(self):
        self.assertTrue(relay.is_internal_harness_op(None, TITLE_MSGS))
        self.assertTrue(relay.is_internal_harness_op("", COMPACT_MSGS))
        self.assertTrue(relay.is_internal_harness_op(None, TITLE_MSGS, {"max_tokens": 128}))
        self.assertFalse(relay.is_internal_harness_op(None, TITLE_MSGS, {"max_tokens": 9999}))
        self.assertIsNone(self.r(base="coach", msgs=TITLE_MSGS))
        # explicit chat never uses legacy matching
        self.assertEqual(self.r(base="coach", op="chat", msgs=TITLE_MSGS), P["coach"])

    def test_legacy_anti_spoofing(self):
        sysm, usr = TITLE_MSGS
        self.assertFalse(relay.is_internal_harness_op(None, [sysm, usr, usr]))
        self.assertFalse(relay.is_internal_harness_op(None, [usr, sysm]))
        self.assertFalse(relay.is_internal_harness_op(None, [sysm]))
        self.assertFalse(relay.is_internal_harness_op(None, [{"role": "system", "content": "other"}, usr]))
        self.assertFalse(relay.is_internal_harness_op(None, [{"role": "system", "content": 5}, usr]))
        self.assertFalse(relay.is_internal_harness_op(None, "nope"))
        self.assertFalse(relay.is_internal_harness_op(None, None))
        self.assertFalse(relay.is_internal_harness_op(None, ["a", "b"]))
        self.assertFalse(relay.is_internal_harness_op(None, [sysm, {"role": "assistant", "content": "x"}]))
        self.assertEqual(self.r(base="coach", msgs=[sysm, usr, usr]), P["coach"])


class PathTests(unittest.TestCase):
    def test_normalize(self):
        n = relay.normalize_request_path
        self.assertEqual(n("/v1/chat/completions"), (CHAT, "", False))
        self.assertEqual(n("/v1/chat/completions/"), (CHAT, "", False))
        self.assertEqual(n("/v1/chat/completions?a=1"), (CHAT, "a=1", False))
        self.assertEqual(n("/v1/chat/%63ompletions"), (CHAT, "", False))
        self.assertEqual(n("/v1/chat/./completions"), (CHAT, "", False))
        self.assertEqual(n("/v1/x/../chat/completions"), (CHAT, "", False))
        self.assertEqual(n("//v1//chat/completions")[0], CHAT)
        self.assertEqual(n("/v1/%2e%2e/admin")[0], "/admin")
        self.assertTrue(n("/v1/chat/%2563ompletions")[2])
        self.assertEqual(n("/")[0], "/")

    def test_rewrite_applies_to_encoded_and_slash_variants(self):
        o = {"messages": [{"role": "user", "content": "q"}]}
        for path in (
            "/v1/chat/%63ompletions",
            "/v1/chat/completions/",
            "/v1/chat/completions?x=1",
            "/v1/./chat/completions",
        ):
            raw, out = rewrite(o, "POL", path=path)
            self.assertNotEqual(raw, out, path)
        for path in ("/v1/responses", "/v1/completions", "/v1/chat/%2563ompletions"):
            raw, out = rewrite(o, "POL", path=path)
            self.assertEqual(raw, out, path)

    def test_strict_raises(self):
        for raw in (
            b"not json",
            b"[]",
            b"",
            b'{"messages":[]}',
            b'{"messages":"x"}',
            b'{"messages":["a"]}',
            b'{"a":1}',
            b"\xff\xfe",
            b"[" * 100000,
        ):
            with self.assertRaises(relay.InvalidChatPayload, msg=raw[:20]):
                relay.rewrite_chat_completions_body(raw, "POST", CHAT, strict=True)
        # strict never applies off the chat route
        raw = b"not json"
        self.assertEqual(
            relay.rewrite_chat_completions_body(raw, "POST", "/v1/embeddings", strict=True), raw
        )
        self.assertEqual(relay.rewrite_chat_completions_body(raw, "POST", CHAT), raw)

    def test_resolver_receives_payload(self):
        seen = {}

        def res(obj):
            seen["obj"] = obj
            return "POL"

        raw = body(max_tokens=128, messages=TITLE_MSGS)
        out = relay.rewrite_chat_completions_body(raw, "POST", CHAT, policy_resolver=res)
        self.assertEqual(seen["obj"]["max_tokens"], 128)
        self.assertEqual(json.loads(out)["messages"][0]["content"], "POL")


class RewriteTests(unittest.TestCase):
    def test_ordering_zero_system(self):
        msgs = [{"role": "user", "content": "harness prompt"}, {"role": "user", "content": "q"}]
        _, out = rewrite({"model": "m", "messages": msgs}, "POL")
        got = json.loads(out)["messages"]
        self.assertEqual(got[0], {"role": "system", "content": "POL"})
        self.assertEqual(got[1:], msgs)

    def test_ordering_one_system(self):
        msgs = [{"role": "system", "content": "mine"}, {"role": "user", "content": "q"}]
        _, out = rewrite({"messages": msgs}, "POL")
        got = json.loads(out)["messages"]
        self.assertEqual([m["content"] for m in got], ["POL", "mine", "q"])

    def test_ordering_multiple_system(self):
        msgs = [
            {"role": "system", "content": "s1"},
            {"role": "system", "content": "s2"},
            {"role": "user", "content": "harness"},
            {"role": "assistant", "content": "a"},
            {"role": "user", "content": "q"},
        ]
        _, out = rewrite({"messages": msgs}, "POL")
        got = json.loads(out)["messages"]
        self.assertEqual([m["content"] for m in got], ["POL", "s1", "s2", "harness", "a", "q"])
        self.assertEqual(got[1:], msgs)

    def test_extra_fields_preserved(self):
        _, out = rewrite({"messages": [], "stream": True, "max_tokens": 5}, "POL")
        o = json.loads(out)
        self.assertTrue(o["stream"])
        self.assertEqual(o["max_tokens"], 5)

    def test_no_policy_unchanged(self):
        raw, out = rewrite({"messages": [{"role": "user", "content": "q"}]}, None)
        self.assertEqual(raw, out)

    def test_whitespace_preserved_when_unchanged(self):
        raw = b'{ "messages": [ ] }'
        self.assertEqual(relay.rewrite_chat_completions_body(raw, "POST", CHAT), raw)

    def test_only_chat_completions_post(self):
        o = {"messages": [{"role": "user", "content": "q"}]}
        for kw in (
            {"path": "/v1/models"},
            {"path": "/v1/completions"},
            {"method": "GET"},
        ):
            raw, out = rewrite(o, "POL", **kw)
            self.assertEqual(raw, out, kw)
        raw, out = rewrite(o, "POL", path="/v1/chat/completions?x=1")
        self.assertNotEqual(raw, out)
        raw, out = rewrite(o, "POL", path="/openai/chat/completions")
        self.assertNotEqual(raw, out)

    def test_non_dict_and_bad_json_and_bad_messages(self):
        for raw in (b"[1,2]", b"not json", b"", b'{"messages":"x"}', b'{"a":1}'):
            out = relay.rewrite_chat_completions_body(raw, "POST", CHAT, policy_text="POL")
            self.assertEqual(raw, out)

    def test_model_and_reasoning_patching(self):
        raw = body(model="local-model", messages=[])
        out = relay.rewrite_chat_completions_body(
            raw, "POST", CHAT, default_model="real", reasoning_effort="low"
        )
        o = json.loads(out)
        self.assertEqual(o["model"], "real")
        self.assertEqual(o["reasoning_effort"], "low")
        o2 = json.loads(
            relay.rewrite_chat_completions_body(
                body(model="x", reasoning_effort="high", messages=[]),
                "POST", CHAT, default_model="real", reasoning_effort="low",
            )
        )
        self.assertEqual(o2["model"], "x")
        self.assertEqual(o2["reasoning_effort"], "high")

    def test_patch_without_policy_on_other_paths(self):
        raw = body(model="", messages=[])
        out = relay.rewrite_chat_completions_body(raw, "POST", "/v1/embeddings", default_model="real")
        self.assertEqual(json.loads(out)["model"], "real")


class CliTests(unittest.TestCase):
    def run_main(self, argv, env=None):
        err, out = io.StringIO(), io.StringIO()
        clean_env = {k: v for k, v in os.environ.items() if not k.startswith("SCIMITAR_")}
        clean_env.update(env or {})
        with mock.patch.object(sys, "argv", ["scimitar_relay.py"] + argv), mock.patch.dict(
            os.environ, clean_env, clear=True
        ), contextlib.redirect_stderr(err), contextlib.redirect_stdout(out):
            rc = relay.main()
        return rc, out.getvalue(), err.getvalue()

    def run_listening(self, argv, env=None):
        class FakeServer:
            def __init__(self, *a, **k):
                pass

            def serve_forever(self):
                raise KeyboardInterrupt

            def server_close(self):
                pass

        with mock.patch.object(relay, "ThreadingHTTPServer", FakeServer):
            return self.run_main(["--port", "0"] + argv, env)

    def test_invalid_policy(self):
        rc, _, err = self.run_main(["--coach-policy", "bogus"])
        self.assertEqual(rc, 2)
        self.assertIn("coach-policy", err)

    def test_invalid_policy_env(self):
        rc, _, _ = self.run_main([], {"SCIMITAR_COACH_POLICY": "nope"})
        self.assertEqual(rc, 2)

    def test_missing_policy_file(self):
        rc, _, err = self.run_main(["--coach-policy-file", "/nonexistent/policy.txt"])
        self.assertEqual(rc, 2)
        self.assertIn("not found", err)

    def test_empty_policy_file(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "p.txt"
            f.write_text("  \n\t\n", encoding="utf-8")
            rc, _, err = self.run_main(["--coach-policy-file", str(f)])
        self.assertEqual(rc, 2)
        self.assertIn("empty", err)

    def test_valid_policy_case_insensitive_and_log(self):
        rc, out, err = self.run_listening(["--coach-policy", "CoAcH"])
        self.assertEqual(rc, 0, err)
        self.assertIn("[scimitar-relay] Listening on", out)
        self.assertIn("policy=coach", out)

    def test_default_log_off(self):
        rc, out, _ = self.run_listening([])
        self.assertEqual(rc, 0)
        self.assertIn("policy=off", out)

    def test_lock_env_and_file_log_no_secrets(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "p.txt"
            f.write_text("Be nice.\n", encoding="utf-8")
            rc, out, _ = self.run_listening(
                ["--coach-policy-file", str(f), "--api-key", "sk-SECRET"],
                {"SCIMITAR_COACH_POLICY_LOCK": "Yes"},
            )
        self.assertEqual(rc, 0)
        self.assertIn("policy=custom-file+locked", out)
        self.assertNotIn("sk-SECRET", out)
        self.assertNotIn("Be nice", out)

    def test_load_policy_file_strips(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "p.txt"
            f.write_text("\n  Hello policy  \n", encoding="utf-8")
            text, err = relay.load_policy_file(str(f))
        self.assertEqual(text, "Hello policy")
        self.assertIsNone(err)


class MockUpstream(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    requests: list = []

    def log_message(self, *a):
        pass

    def _record(self, data=b""):
        MockUpstream.requests.append(
            {"method": self.command, "path": self.path, "headers": dict(self.headers), "body": data}
        )

    def do_GET(self):
        self._record()
        out = b'{"data":[{"id":"m"}]}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0") or "0")
        data = self.rfile.read(n)
        self._record(data)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        self.wfile.write(b'data: {"choices":[{"delta":{"content":"hi"}}]}\n\n')
        self.wfile.write(b"data: [DONE]\n\n")


class E2ETests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.up = http.server.HTTPServer(("127.0.0.1", 0), MockUpstream)
        threading.Thread(target=cls.up.serve_forever, daemon=True).start()
        cls.up_port = cls.up.server_address[1]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.bin_path = Path(cls.tmp.name) / "Test.bin"
        cls.bin_data = bytes(range(256)) * 8
        cls.bin_path.write_bytes(cls.bin_data)
        cls.servers = []

    @classmethod
    def tearDownClass(cls):
        for s in cls.servers:
            s.shutdown()
            s.server_close()
        cls.up.shutdown()
        cls.up.server_close()
        cls.tmp.cleanup()

    def start_relay(self, **kw):
        params = dict(
            upstream_scheme="http",
            upstream_host="127.0.0.1",
            upstream_port=self.up_port,
            upstream_prefix="",
            api_key="",
            default_model="",
            reasoning_effort="",
            sse_pace_s=0,
            serve_bin_path=None,
            insecure_tls=False,
        )
        params.update(kw)
        srv = relay.ThreadingHTTPServer(("127.0.0.1", 0), relay.make_handler(**params))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.servers.append(srv)
        return srv.server_address[1]

    def request(self, port, method, path, payload=None, headers=None):
        MockUpstream.requests.clear()
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        h = dict(headers or {})
        data = None
        if payload is not None:
            data = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
            h.setdefault("Content-Type", "application/json")
        c.request(method, path, body=data, headers=h)
        r = c.getresponse()
        resp = (r.status, r.getheader("Content-Type"), r.read())
        c.close()
        return resp

    MSGS = [{"role": "system", "content": "client sys"}, {"role": "user", "content": "do my homework"}]

    def upstream_msgs(self):
        self.assertEqual(len(MockUpstream.requests), 1)
        return json.loads(MockUpstream.requests[0]["body"])["messages"]

    def test_chat_rewrite_and_sse_passthrough(self):
        port = self.start_relay(coach_policy="coach")
        status, ctype, data = self.request(
            port, "POST", CHAT, {"model": "m", "stream": True, "messages": self.MSGS}
        )
        self.assertEqual(status, 200)
        self.assertIn("text/event-stream", ctype)
        self.assertIn(b"data: [DONE]", data)
        self.assertIn(b'"content":"hi"', data)
        msgs = self.upstream_msgs()
        self.assertEqual(msgs[0], {"role": "system", "content": P["coach"]})
        self.assertEqual(msgs[1:], self.MSGS)

    def test_scimitar_headers_not_forwarded(self):
        port = self.start_relay(coach_policy="coach")
        self.request(
            port, "POST", CHAT, {"messages": self.MSGS},
            {"X-Scimitar-Mode": "socratic", "X-Scimitar-Op": "chat"},
        )
        hdrs = {k.lower() for k in MockUpstream.requests[0]["headers"]}
        self.assertFalse([h for h in hdrs if h.startswith("x-scimitar")])
        self.assertEqual(self.upstream_msgs()[0]["content"], P["socratic"])

    def test_mode_header_switching_and_lock(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True)
        self.request(port, "POST", CHAT, {"messages": self.MSGS}, {"X-Scimitar-Mode": "sparring"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["sparring"])
        for m in ("reference", "ref", "off"):
            self.request(port, "POST", CHAT, {"messages": self.MSGS}, {"X-Scimitar-Mode": m})
            self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])

    def test_title_and_compact_exempt_valid_shape(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True)
        for op, msgs, mt in (("title", TITLE_MSGS, 128), ("compact", COMPACT_MSGS, 1024)):
            raw = body(model="m", stream=True, max_tokens=mt, messages=msgs)
            self.request(port, "POST", CHAT, raw, {"X-Scimitar-Op": op})
            self.assertEqual(MockUpstream.requests[0]["body"], raw)

    def test_spoofed_op_still_injected_under_lock(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True)
        for op in ("title", "compact"):
            self.request(port, "POST", CHAT, {"max_tokens": 64, "messages": self.MSGS}, {"X-Scimitar-Op": op})
            self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])
        # header/prompt mismatch
        self.request(port, "POST", CHAT, {"max_tokens": 64, "messages": COMPACT_MSGS}, {"X-Scimitar-Op": "title"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])
        # right prompt but tools or oversized max_tokens
        self.request(port, "POST", CHAT, {"max_tokens": 64, "tools": [], "messages": TITLE_MSGS}, {"X-Scimitar-Op": "title"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])
        self.request(port, "POST", CHAT, {"max_tokens": 5000, "messages": TITLE_MSGS}, {"X-Scimitar-Op": "title"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])

    def test_legacy_title_fallback_and_spoofing(self):
        port = self.start_relay(coach_policy="coach")
        raw = body(max_tokens=128, messages=TITLE_MSGS)
        self.request(port, "POST", CHAT, raw)
        self.assertEqual(MockUpstream.requests[0]["body"], raw)
        # explicit chat op: injected despite matching prompt
        self.request(port, "POST", CHAT, raw, {"X-Scimitar-Op": "chat"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])
        # multi-turn: injected
        multi = TITLE_MSGS + [{"role": "user", "content": "more"}]
        self.request(port, "POST", CHAT, {"max_tokens": 128, "messages": multi})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"])

    def test_encoded_and_slash_paths_injected(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True)
        for path in ("/v1/chat/%63ompletions", "/v1/chat/completions/", "/v1/chat/completions?x=1"):
            self.request(port, "POST", path, {"messages": self.MSGS})
            self.assertEqual(self.upstream_msgs()[0]["content"], P["coach"], path)
            self.assertEqual(MockUpstream.requests[0]["path"].split("?")[0], CHAT)
        self.assertEqual(MockUpstream.requests[0]["path"], CHAT + "?x=1")

    def test_locked_blocks_other_post_endpoints(self):
        for kw in (dict(coach_policy="coach"), dict(custom_policy_text="CUSTOM")):
            port = self.start_relay(policy_locked=True, **kw)
            for path in (
                "/v1/responses",
                "/v1/completions",
                "/v1/chat/%2563ompletions",
                "/v1/embeddings",
                "/v1/openai/chat/completions",
            ):
                MockUpstream.requests.clear()
                status, _, data = self.request(port, "POST", path, {"messages": self.MSGS})
                self.assertEqual(status, 403, path)
                self.assertIn(b"endpoint blocked by coach-policy-lock", data)
                self.assertEqual(MockUpstream.requests, [], path)

    def test_locked_off_does_not_block_other_endpoints(self):
        port = self.start_relay(coach_policy="off", policy_locked=True)
        status, _, _ = self.request(port, "POST", "/v1/embeddings", {"input": "x"})
        self.assertEqual(status, 200)

    def test_locked_get_still_works(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True)
        status, _, _ = self.request(port, "GET", "/v1/models")
        self.assertEqual(status, 200)

    def test_dot_segment_escape_rejected(self):
        port = self.start_relay(coach_policy="coach")
        for path in ("/v1/../admin", "/v1/%2e%2e/admin"):
            status, _, _ = self.request(port, "GET", path)
            self.assertEqual(status, 404, path)
            self.assertEqual(MockUpstream.requests, [])

    def test_fail_closed_on_bad_chat_payload(self):
        port = self.start_relay(coach_policy="coach")
        bad = (
            b"not json",
            b"[1]",
            b"\xff\xfe",
            b'{"messages":[]}',
            b'{"messages":"x"}',
            b'{"messages":["a"]}',
            b"[" * 100000,
            b"",
        )
        for raw in bad:
            status, _, data = self.request(port, "POST", CHAT, raw)
            self.assertEqual(status, 400, raw[:20])
            self.assertIn(b"invalid chat completions payload", data)
            self.assertEqual(MockUpstream.requests, [])

    def test_fail_closed_applies_with_mode_header_when_off(self):
        port = self.start_relay()
        status, _, _ = self.request(port, "POST", CHAT, b"not json", {"X-Scimitar-Mode": "coach"})
        self.assertEqual(status, 400)
        # no policy could apply: legacy passthrough preserved
        status, _, _ = self.request(port, "POST", CHAT, b"not json")
        self.assertEqual(status, 200)
        self.assertEqual(MockUpstream.requests[0]["body"], b"not json")

    def test_non_chat_bad_json_not_rejected(self):
        port = self.start_relay(coach_policy="coach")
        status, _, _ = self.request(port, "POST", "/v1/embeddings", b"not json")
        self.assertEqual(status, 200)

    def test_double_encoded_post_rejected_when_policy_may_apply(self):
        port = self.start_relay(coach_policy="coach")
        status, _, _ = self.request(port, "POST", "/v1/chat/%2563ompletions", {"messages": self.MSGS})
        self.assertEqual(status, 400)

    def test_custom_policy_file_locked(self):
        port = self.start_relay(custom_policy_text="CUSTOM RULES", policy_locked=True)
        self.request(port, "POST", CHAT, {"messages": self.MSGS}, {"X-Scimitar-Mode": "reference"})
        msgs = self.upstream_msgs()
        self.assertEqual(msgs[0], {"role": "system", "content": "CUSTOM RULES"})
        self.assertEqual(msgs[1:], self.MSGS)

    def test_backward_compat_off_byte_for_byte(self):
        port = self.start_relay()
        raw = b'{ "model" : "m",  "messages": [ {"role":"user","content":"hi"} ] }'
        self.request(port, "POST", CHAT, raw)
        self.assertEqual(MockUpstream.requests[0]["body"], raw)

    def test_off_locked_ignores_header(self):
        port = self.start_relay(coach_policy="off", policy_locked=True)
        raw = body(messages=self.MSGS)
        self.request(port, "POST", CHAT, raw, {"X-Scimitar-Mode": "coach"})
        self.assertEqual(MockUpstream.requests[0]["body"], raw)

    def test_off_unlocked_mode_header_enables(self):
        port = self.start_relay()
        self.request(port, "POST", CHAT, {"messages": self.MSGS}, {"X-Scimitar-Mode": "ref"})
        self.assertEqual(self.upstream_msgs()[0]["content"], P["reference"])

    def test_models_untouched(self):
        port = self.start_relay(coach_policy="coach")
        status, _, data = self.request(port, "GET", "/v1/models")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(data)["data"][0]["id"], "m")
        self.assertEqual(MockUpstream.requests[0]["body"], b"")
        self.assertEqual(MockUpstream.requests[0]["path"], "/v1/models")

    def test_non_chat_post_untouched(self):
        port = self.start_relay(coach_policy="coach")
        raw = body(input="x", messages=[{"role": "user", "content": "q"}])
        self.request(port, "POST", "/v1/embeddings", raw)
        self.assertEqual(MockUpstream.requests[0]["body"], raw)

    def test_serve_bin_untouched(self):
        port = self.start_relay(coach_policy="coach", policy_locked=True, serve_bin_path=self.bin_path)
        with mock.patch.object(relay.time, "sleep", lambda s: None):
            status, ctype, data = self.request(port, "GET", "/Test.bin")
            self.assertEqual(status, 200)
            self.assertEqual(ctype, "application/macbinary")
            self.assertEqual(data, self.bin_data)
            status, _, page = self.request(port, "GET", "/")
            self.assertEqual(status, 200)
            self.assertIn(b"Test.bin", page)
        self.assertEqual(MockUpstream.requests, [])

    def test_non_v1_rejected(self):
        port = self.start_relay()
        status, _, _ = self.request(port, "GET", "/etc/passwd")
        self.assertEqual(status, 404)


if __name__ == "__main__":
    unittest.main()
