"""End-to-end checks of the actual TCP server and SQLite state."""
import os
import socket
import subprocess
import tempfile
import time
import sqlite3
from contextlib import closing
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / ("server.exe" if os.name == "nt" else "server")
CLIENT = ROOT / ("client.exe" if os.name == "nt" else "client")


class Peer:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), 2)
        self.sock.settimeout(35)
        self.buffer = b""

    def ask(self, message, fragment=False):
        data = (message + "\r\n").encode("utf-8")
        if fragment:
            for byte in data:
                self.sock.sendall(bytes([byte]))
        else:
            self.sock.sendall(data)
        return self.recv()

    def recv(self):
        while b"\r\n" not in self.buffer:
            part = self.sock.recv(4096)
            assert part, "server disconnected"
            self.buffer += part
        line, self.buffer = self.buffer.split(b"\r\n", 1)
        text = line.decode("utf-8")
        assert "|" not in text.replace("\\n", ""), text
        return text

    def close(self):
        self.sock.close()


def start_server(port, db_path, seed=False, cwd=ROOT, use_defaults=False):
    env = os.environ.copy()
    if not seed:
        env["EXAM_SKIP_SEED"] = "1"
    else:
        env.pop("EXAM_SKIP_SEED", None)
    args = [str(SERVER)] if use_defaults else [str(SERVER), str(port), str(db_path)]
    proc = subprocess.Popen(args, cwd=cwd, env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    for _ in range(100):
        if proc.poll() is not None:
            out, err = proc.communicate()
            raise AssertionError(f"server exited: {out!r} {err!r}")
        try:
            p = Peer(port)
            p.close()
            return proc
        except OSError:
            time.sleep(.05)
    proc.kill()
    raise AssertionError("server did not listen")


def stop_server(proc):
    proc.terminate()
    try:
        proc.communicate(timeout=3)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.communicate(timeout=3)


def port_available():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def test_text_protocol():
    with tempfile.TemporaryDirectory() as folder:
        port = port_available()
        db_path = Path(folder) / "question.db"
        server = start_server(port, db_path, seed=True)
        peers = []
        try:
            owner, student, stranger = [Peer(port) for _ in range(3)]
            peers.extend((owner, student, stranger))
            assert student.ask("LIST ROOMS") == "401 LOGIN_REQUIRED"
            for peer, name in ((owner, "owner"), (student, "student"), (stranger, "other")):
                assert peer.ask(f'REGISTER {name} pw', fragment=True) == "110"
                assert peer.ask(f"LOGIN {name} pw") == "111"
            assert student.ask("ADDQ x") == "400 UNKNOWN_COMMAND"
            assert student.ask("CHPASS pw next") == "400 UNKNOWN_COMMAND"
            assert owner.ask("CREATE ROOM room1 2 60") == "120"
            assert owner.ask("LIST ROOMS").startswith('121')
            assert student.ask("JOIN ROOM room1") == "122"
            assert stranger.ask("START ROOM room1") == "403 FORBIDDEN"
            student.sock.sendall(b"AWAIT ROOM room1\r\n")
            assert owner.ask("START ROOM room1") == "123"
            exam = student.recv()
            assert exam.startswith("125 ") and "Q" in exam
            assert stranger.ask("JOIN ROOM room1") == "409 ROOM_NOT_WAITING"
            assert student.ask("ANSWER ROOM room1 1 A") == "126"
            assert student.ask("ANSWER ROOM room1 1 B") == "126"
            assert student.ask("SUBMIT ROOM room1").startswith("127 ")
            assert student.ask("ANSWER ROOM room1 1 A") == "409 EXAM_CLOSED"
            assert owner.ask("RESULTS ROOM room1").startswith("129 ")
            practice = student.ask("CREATE PRACTICE 2 30")
            assert practice.startswith("131 ")
            import shlex
            practice_id = shlex.split(practice)[1]
            assert student.ask(f"QUESTIONS PRACTICE {practice_id} 1").startswith("132 ")
            with closing(sqlite3.connect(db_path)) as db:
                correct = db.execute("SELECT q.correct FROM practice_questions pq JOIN questions q ON q.id=pq.question_id WHERE pq.practice_id=? AND pq.position=1", (practice_id,)).fetchone()[0]
            assert student.ask(f"ANSWER PRACTICE {practice_id} 1 {correct}") == "126"
            assert student.ask(f"SUBMIT PRACTICE {practice_id}") == '133 "1" "2"'
            assert student.ask(f"STATUS PRACTICE {practice_id}").startswith("133 ")
            assert owner.ask("CREATE ROOM timed 1 10") == "120"
            assert student.ask("JOIN ROOM timed") == "122"
            assert owner.ask("START ROOM timed") == "123"
            time.sleep(11)
            assert student.recv().startswith("210 ")
            assert student.ask("STATUS ROOM timed").startswith("127 ")
            assert owner.ask('CREATE ROOM "phong co dau cach" 1 60') == "120"
            exam_ui = subprocess.Popen([str(CLIENT), "127.0.0.1", str(port)],
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       text=True, encoding="utf-8", cwd=ROOT)
            try:
                exam_ui.stdin.write('1\nexam_ui\npw\n2\nexam_ui\npw\n3\nphong co dau cach\n')
                exam_ui.stdin.flush()
                for _ in range(100):
                    with closing(sqlite3.connect(db_path)) as db:
                        joined = db.execute("SELECT COUNT(*) FROM enrollments e JOIN rooms r ON r.id=e.room_id WHERE r.name=?", ("phong co dau cach",)).fetchone()[0]
                    if joined:
                        break
                    time.sleep(.05)
                assert joined == 1
                assert owner.ask('START ROOM "phong co dau cach"') == "123"
                stdout, stderr = exam_ui.communicate(input="1\nA\ns\ny\n0\n", timeout=10)
                assert exam_ui.returncode == 0 and "EXAM RESULT" in stdout, stdout + stderr
                assert "EXAM INSTRUCTIONS" in stdout and "Answer A saved for question 1." in stdout
                assert "SCORE|" not in stdout and "ERR|" not in stdout
                assert " A. " in stdout and any(ord(c)>127 for c in stdout)
            finally:
                if exam_ui.poll() is None:
                    exam_ui.kill()
                    exam_ui.communicate()
            # Two commands in one TCP write remain two separate lines.
            owner.sock.sendall(b"LIST ROOMS\r\nLIST ROOMS\r\n")
            assert owner.recv().startswith("121")
            assert owner.recv().startswith("121")
            ui = subprocess.run([str(CLIENT), "127.0.0.1", str(port)],
                                input="2\nowner\npw\n6\n1\n30\n1\nA\ns\ny\n0\n",
                                text=True, encoding="utf-8", capture_output=True, timeout=10, cwd=ROOT)
            # Use an account without another active session.
            assert "This account is already logged in on another connection." in ui.stdout
            assert owner.ask("LOGOUT") == "112"
            ui = subprocess.run([str(CLIENT), "127.0.0.1", str(port)],
                                input="2\nowner\npw\n6\n1\n30\n1\nA\ns\ny\n0\n",
                                text=True, encoding="utf-8", capture_output=True, timeout=10, cwd=ROOT)
            assert ui.returncode == 0 and "PRACTICE RESULT" in ui.stdout
            assert "You answered" in ui.stdout and "SCORE|PRACTICE" not in ui.stdout
            assert any(ord(c) > 127 for c in ui.stdout)
            with closing(sqlite3.connect(db_path)) as db:
                assert db.execute("SELECT COUNT(*) FROM questions").fetchone()[0] == 50
                assert db.execute("PRAGMA foreign_key_check").fetchall() == []
        finally:
            for peer in peers:
                peer.close()
            stop_server(server)



def login_peer(port, name):
    peer = Peer(port)
    assert peer.ask(f"REGISTER {name} pw") == "110"
    assert peer.ask(f"LOGIN {name} pw") == "111"
    return peer


def wait_for_login(peer, name):
    for _ in range(50):
        result = peer.ask(f"LOGIN {name} pw")
        if result == "111":
            return
        assert result == "409 ALREADY_LOGGED_IN", result
        time.sleep(.05)
    raise AssertionError("disconnected session was not released")


def test_sessions_results_restart():
    import shlex
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / "question.db"
        port = port_available()
        server = start_server(port, db_path, seed=True)
        peers = []
        try:
            owner, alice, bob = [login_peer(port, n) for n in ("teacher", "alice", "bob")]
            peers.extend((owner, alice, bob))
            duplicate = Peer(port)
            peers.append(duplicate)
            assert duplicate.ask("LOGIN alice pw") == "409 ALREADY_LOGGED_IN"
            assert duplicate.ask("LIST ROOMS") == "401 LOGIN_REQUIRED"
            with closing(sqlite3.connect(db_path)) as db:
                hashes = db.execute("SELECT password FROM users").fetchall()
                assert all(value.startswith("pbkdf2$") and value != "pw" for value, in hashes)
                # Legacy accounts remain usable without an admin role in the protocol.
                db.execute("UPDATE users SET role='admin' WHERE username='teacher'")
                db.commit()
            assert owner.ask("LOGOUT") == "112"
            assert owner.ask("LOGIN teacher pw") == "111"
            assert owner.ask("CREATE ROOM lobby 2 60") == "120"
            assert alice.ask("JOIN ROOM lobby") == "122"
            alice.sock.sendall(b"AWAIT ROOM lobby\r\n")
            time.sleep(.15)
            alice.close()
            wait_for_login(duplicate, "alice")
            assert duplicate.ask("JOIN ROOM lobby") == "122"
            assert bob.ask("JOIN ROOM lobby") == "122"
            assert owner.ask("START ROOM lobby") == "123"
            exam = shlex.split(duplicate.ask("QUESTIONS ROOM lobby"))
            assert exam[:2] == ["125", "lobby"] and exam[3] == "2"
            with closing(sqlite3.connect(db_path)) as db:
                rows = db.execute("SELECT rq.position,q.text,q.a,q.b,q.c,q.d,q.correct FROM room_questions rq JOIN questions q ON q.id=rq.question_id JOIN rooms r ON r.id=rq.room_id WHERE r.name='lobby' ORDER BY rq.position").fetchall()
            # Exact payload comparison: no extra correct-answer field is transmitted.
            expected = exam[:4]
            for pos, text, a, b, c, d, correct in rows:
                expected.extend(("ROW", "Q", str(pos), text, a, b, c, d, ""))
                assert duplicate.ask(f"ANSWER ROOM lobby {pos} {correct}") == "126"
            assert exam == expected, exam
            duplicate.close()
            resumed = Peer(port)
            peers.append(resumed)
            wait_for_login(resumed, "alice")
            restored = shlex.split(resumed.ask("QUESTIONS ROOM lobby"))
            expected = restored[:4]
            for pos, text, a, b, c, d, correct in rows:
                expected.extend(("ROW", "Q", str(pos), text, a, b, c, d, correct))
            assert restored == expected
            assert resumed.ask("SUBMIT ROOM lobby") == '127 "2" "2"'
            assert owner.ask("RESULTS ROOM lobby") == "409 ROOM_NOT_FINISHED"
            assert bob.ask("SUBMIT ROOM lobby") == '127 "0" "2"'
            expected_results = ['129', 'ROW', 'R', 'alice', '2', '2', '0', 'ROW', 'R', 'bob', '0', '2', '0']
            assert shlex.split(owner.ask("RESULTS ROOM lobby")) == expected_results
        finally:
            for peer in peers:
                peer.close()
            stop_server(server)
        server = start_server(port, db_path, seed=True)
        try:
            reader = Peer(port)
            try:
                assert reader.ask("LOGIN teacher pw") == "111"
                assert shlex.split(reader.ask("RESULTS ROOM lobby")) == expected_results
                assert '"FINISHED"' in reader.ask("LIST ROOMS")
                with closing(sqlite3.connect(db_path)) as db:
                    assert db.execute("SELECT COUNT(*) FROM questions").fetchone()[0] == 50
                    assert db.execute("SELECT COUNT(*) FROM exam_answers").fetchone()[0] == 2
                    assert db.execute("PRAGMA foreign_key_check").fetchall() == []
            finally:
                reader.close()
        finally:
            stop_server(server)


def test_quoting_escape_and_validation():
    import shlex
    with tempfile.TemporaryDirectory() as folder:
        port = port_available()
        db_path = Path(folder) / "question.db"
        server = start_server(port, db_path, seed=True)
        peer = None
        try:
            peer = login_peer(port, "codec")
            # Includes Vietnamese, spaces, a quote and a backslash. Verify round trip.
            name = 'Phòng "A" \\ test'
            quoted = '"' + name.replace('\\', '\\\\').replace('"', '\\"') + '"'
            assert peer.ask(f"CREATE ROOM {quoted} 1 30", fragment=True) == "120"
            fields = shlex.split(peer.ask("LIST ROOMS"))
            assert fields == ['121', 'ROW', 'R', name, 'WAITING', '1', '30', 'codec']
            assert peer.ask('CREATE ROOM "unterminated 1 30') == "400 BAD_REQUEST"
            assert peer.ask(r'CREATE ROOM "bad\z" 1 30') == "400 BAD_REQUEST"
            assert peer.ask('REGISTER unwanted pw student ""') == "400 BAD_REQUEST"
            assert peer.ask("CREATE ROOM wrong 0 30") == "400 BAD_REQUEST"
            for obsolete in ("PQUESTION 1 1", "PANSWER 1 1 A", "PSUBMIT 1", "PSTATUS 1", "PRACTICE 1 30"):
                assert peer.ask(obsolete) == "400 UNKNOWN_COMMAND"
            assert peer.ask("LOGOUT") == "112"
            assert peer.ask("REGISTER ROOM pw") == "110"
            assert peer.ask("LOGIN ROOM pw") == "111"
            assert peer.ask("LOGOUT") == "112"
            assert peer.ask("LOGIN codec pw") == "111"
            assert peer.ask("CREATE PRACTICE 51 30") == "400 BAD_REQUEST"
            assert peer.ask("START ROOM missing") == "404 ROOM_NOT_FOUND"
            assert peer.ask(f"START ROOM {quoted}") == "409 NO_PARTICIPANTS"
            assert peer.ask("LOGOUT") == "112"
            assert peer.ask("LOGIN codec wrong") == "401 CREDENTIALS"
            assert peer.ask("LOGIN codec pw") == "111"
            practice = shlex.split(peer.ask("CREATE PRACTICE 1 10"))
            time.sleep(11)
            assert peer.ask(f"STATUS PRACTICE {practice[1]}") == '133 "0" "1"'
        finally:
            if peer:
                peer.close()
            stop_server(server)


def test_activity_log_file():
    from concurrent.futures import ThreadPoolExecutor
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / "question.db"
        log_path = Path(folder) / "logs" / "server.log"
        port = port_available()
        server = start_server(port, db_path, seed=True, cwd=folder)
        try:
            def activity(i):
                peer = Peer(port)
                try:
                    assert peer.ask(f"REGISTER logger{i} secret-not-for-log") == "110"
                    assert peer.ask(f"LOGIN logger{i} secret-not-for-log") == "111"
                    assert peer.ask(f'CREATE ROOM "Phong {i}" 1 60') == "120"
                    assert peer.ask("LOGOUT") == "112"
                finally:
                    peer.close()
            with ThreadPoolExecutor(max_workers=6) as pool:
                list(pool.map(activity, range(6)))
            before = log_path.read_bytes()
            lines = before.decode("utf-8").splitlines()
            assert sum('event="REGISTER"' in line for line in lines) == 6
            assert sum('event="LOGIN"' in line for line in lines) == 6
            assert sum('event="CREATE_ROOM"' in line for line in lines) == 6
            assert sum('event="LOGOUT"' in line for line in lines) == 6
            assert all(' user_id=' in line and ' event="' in line and ' detail="' in line
                       and line.endswith('"') for line in lines)
            assert b"secret-not-for-log" not in before
            with closing(sqlite3.connect(db_path)) as conn:
                assert conn.execute("SELECT COUNT(*) FROM logs WHERE event='CREATE_ROOM'").fetchone()[0] == 6
        finally:
            stop_server(server)
        preserved = log_path.read_bytes()
        server = start_server(port, db_path, cwd=folder)
        try:
            after = log_path.read_bytes()
            assert after.startswith(preserved)
            assert after.count(b'event="SERVER_STARTED"') == 2
        finally:
            stop_server(server)


def test_client_messages_and_default_port():
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / "question.db"
        server = start_server(5500, db_path, seed=True, cwd=folder, use_defaults=True)
        try:
            owner = login_peer(5500, "ui_default")
            try:
                assert owner.ask("CREATE ROOM completed 1 60") == "120"
                assert owner.ask("JOIN ROOM completed") == "122"
                assert owner.ask("START ROOM completed") == "123"
                assert owner.ask("SUBMIT ROOM completed") == '127 "0" "1"'
                assert owner.ask("LOGOUT") == "112"
            finally:
                owner.close()
            other = login_peer(5500, "other_owner")
            try:
                assert other.ask("CREATE ROOM restricted 1 60") == "120"
            finally:
                other.close()
            commands = ("1\nui_default\npw\n2\nui_default\nwrong\n2\nui_default\npw\n99\n"
                        "3\nmissing_room\n4\nrestricted\n"
                        "2\nPhòng học\n2\n60\n1\n4\nPhòng học\n5\ncompleted\n"
                        "6\n1\n30\n1\nA\ns\ny\n6\n1\n30\n1\nA\ns\nn\ns\nx\ns\ny\n7\n"
                        "1\nnew_ui\npw\n0\n")
            ui = subprocess.run([str(CLIENT)], input=commands, text=True, encoding="utf-8",
                                capture_output=True, timeout=15, cwd=folder)
            assert ui.returncode == 0, ui.stderr
            for text in ("127.0.0.1:5500", "The room is not found.",
                         "You do not have permission to perform this operation.", "This username is already taken.",
                         "The username or password is incorrect.", "Login successful",
                         "Please select an option from 0 to 7.", "Room created successfully!",
                         "Room name: Phòng học", "ROOM LIST", "Waiting",
                         "No participants have joined.", "ROOM RESULTS: completed", "Early submission",
                         "PRACTICE RESULT", "PRACTICE INSTRUCTIONS", "Submission cancelled.",
                         "Please enter y or n.",
                         "You have been logged out.", "Registration successful."):
                assert text in ui.stdout, (text, ui.stdout)
            for raw in ("ERR|", "OK|", "SCORE|", "STATUS|"):
                assert raw not in ui.stdout, ui.stdout
            assert ui.stdout.count('=== PRACTICE RESULT ===') == 2
            waiting = ui.stdout.split('Submission cancelled.', 1)[1]
            assert 'MAIN MENU' not in waiting.split('=== PRACTICE RESULT ===', 1)[0]
            # UTF-8 Vietnamese column contents align with their headers.
            lines = ui.stdout.splitlines()
            header = next(line for line in lines if line.startswith("Room name  "))
            row = next(line for line in lines if line.startswith("Phòng học  "))
            assert header.index("Status") == row.index("Waiting")
        finally:
            stop_server(server)


def test_fifty_question_bank_and_upgrade():
    import shlex
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / "question.db"
        port = port_available()
        server = start_server(port, db_path, seed=True, cwd=folder)
        try:
            peer = login_peer(port, "fifty")
            try:
                with closing(sqlite3.connect(db_path)) as db:
                    bank = db.execute("SELECT * FROM questions ORDER BY id").fetchall()
                    assert len(bank) == 50 and len({row[1] for row in bank}) == 50
                    for row in bank:
                        assert len(row[1].encode('utf-8')) < 208
                        assert all(len(option.encode('utf-8')) < 108 for option in row[2:6])
                        assert row[6] in 'ABCD'
                assert peer.ask("CREATE ROOM full_bank 50 180") == "120"
                assert peer.ask("JOIN ROOM full_bank") == "122"
                assert peer.ask("START ROOM full_bank") == "123"
                payload = shlex.split(peer.ask("QUESTIONS ROOM full_bank"))
                assert payload[3] == '50' and payload.count('ROW') == 50
                with closing(sqlite3.connect(db_path)) as db:
                    rows = db.execute("SELECT rq.position,q.correct FROM room_questions rq JOIN questions q ON q.id=rq.question_id JOIN rooms r ON r.id=rq.room_id WHERE r.name='full_bank' ORDER BY rq.position").fetchall()
                for pos, correct in rows:
                    assert peer.ask(f"ANSWER ROOM full_bank {pos} {correct}") == '126'
                assert peer.ask("SUBMIT ROOM full_bank") == '127 "50" "50"'
                practice_id = shlex.split(peer.ask('CREATE PRACTICE 50 180'))[1]
                assert peer.ask(f'QUESTIONS PRACTICE {practice_id} 50').startswith('132 "50"')
                with closing(sqlite3.connect(db_path)) as db:
                    row = db.execute("SELECT q.correct FROM practice_questions pq JOIN questions q ON q.id=pq.question_id WHERE practice_id=? AND position=50", (practice_id,)).fetchone()
                assert peer.ask(f'ANSWER PRACTICE {practice_id} 50 {row[0]}') == '126'
                assert peer.ask(f'SUBMIT PRACTICE {practice_id}') == '133 "1" "50"'
            finally:
                peer.close()
        finally:
            stop_server(server)
        # A separate fixture emulates the original sample bank, with an account
        # and an existing exam reference that migration must preserve.
        legacy_path = Path(folder) / 'legacy.db'
        with closing(sqlite3.connect(db_path)) as source, closing(sqlite3.connect(legacy_path)) as legacy:
            source.backup(legacy)
            legacy.execute('DELETE FROM practice_answers')
            legacy.execute('DELETE FROM practice_questions')
            legacy.execute('DELETE FROM practices')
            legacy.execute('DELETE FROM results')
            legacy.execute('DELETE FROM exam_answers')
            legacy.execute('DELETE FROM room_questions WHERE question_id > 20')
            legacy.execute('DELETE FROM questions WHERE id > 20')
            legacy.commit()
            original = legacy.execute('SELECT * FROM questions ORDER BY id').fetchall()
            users = legacy.execute('SELECT * FROM users').fetchall()
            refs = legacy.execute('SELECT * FROM room_questions').fetchall()
        for _ in range(2):
            server = start_server(port, legacy_path, seed=True, cwd=folder)
            stop_server(server)
            with closing(sqlite3.connect(legacy_path)) as legacy:
                assert legacy.execute('SELECT COUNT(*) FROM questions').fetchone()[0] == 50
                assert legacy.execute('SELECT * FROM questions WHERE id<=20 ORDER BY id').fetchall() == original
                assert legacy.execute('SELECT * FROM users').fetchall() == users
                assert legacy.execute('SELECT * FROM room_questions').fetchall() == refs
                assert legacy.execute('PRAGMA foreign_key_check').fetchall() == []
        # Modified/custom banks stay unchanged, including EXAM_SKIP_SEED use.
        with closing(sqlite3.connect(legacy_path)) as legacy:
            legacy.execute('DELETE FROM questions WHERE id>20')
            legacy.execute("UPDATE questions SET topic='custom' WHERE id=1")
            legacy.commit()
        server = start_server(port, legacy_path, seed=True, cwd=folder)
        try:
            peer = Peer(port)
            try:
                assert peer.ask('LOGIN fifty pw') == '111'
                assert peer.ask('CREATE PRACTICE 21 60') == '409 NOT_ENOUGH_QUESTIONS'
                with closing(sqlite3.connect(legacy_path)) as legacy:
                    assert legacy.execute('SELECT COUNT(*) FROM questions').fetchone()[0] == 20
            finally:
                peer.close()
        finally:
            stop_server(server)


def test_practice_wait_then_expire():
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / 'question.db'
        port = port_available()
        server = start_server(port, db_path, seed=True, cwd=folder)
        ui = None
        output_path = Path(folder) / 'practice-client.txt'
        try:
            with output_path.open('wb') as output:
                ui = subprocess.Popen([str(CLIENT), '127.0.0.1', str(port)],
                                      stdin=subprocess.PIPE, stdout=output, stderr=output, cwd=folder)
                ui.stdin.write(b'1\nwaiter\npw\n2\nwaiter\npw\n6\n1\n60\n1\nA\ns\nn\n')
                ui.stdin.flush()
                for _ in range(100):
                    text = output_path.read_text(encoding='utf-8')
                    if 'Submission cancelled.' in text and text.count('Enter a question number to answer/change') >= 3:
                        break
                    time.sleep(.05)
                assert 'Submission cancelled.' in text and text.count('Enter a question number to answer/change') >= 3, text
                assert text.count('=== MAIN MENU') == 1 and 'PRACTICE RESULT' not in text
                with closing(sqlite3.connect(db_path)) as db:
                    assert db.execute('SELECT score FROM practices').fetchone()[0] is None
                    # Advance this isolated fixture's deadline, then let the real
                    # server monitor grade it while the client stays on screen.
                    db.execute('UPDATE practices SET end_at=?', (int(time.time())-1,))
                    db.commit()
                for _ in range(100):
                    with closing(sqlite3.connect(db_path)) as db:
                        score = db.execute('SELECT score FROM practices').fetchone()[0]
                    if score is not None:
                        break
                    time.sleep(.05)
                assert score is not None
                ui.communicate(input=b'r\n0\n', timeout=5)
            text = output_path.read_text(encoding='utf-8')
            assert ui.returncode == 0 and text.count('=== PRACTICE RESULT ===') == 1, text
            after_wait = text.split('Submission cancelled.', 1)[1]
            assert after_wait.index('PRACTICE RESULT') < after_wait.index('MAIN MENU')
        finally:
            if ui and ui.poll() is None:
                ui.kill()
                ui.communicate()
            stop_server(server)


def test_practice_select_and_change_answers():
    with tempfile.TemporaryDirectory() as folder:
        db_path = Path(folder) / 'question.db'
        port = port_available()
        server = start_server(port, db_path, seed=True, cwd=folder)
        ui = None
        output_path = Path(folder) / 'practice-edit.txt'
        try:
            with output_path.open('wb') as output:
                ui = subprocess.Popen([str(CLIENT), '127.0.0.1', str(port)],
                                      stdin=subprocess.PIPE, stdout=output, stderr=output, cwd=folder)
                ui.stdin.write(b'1\neditor\npw\n2\neditor\npw\n6\n2\n60\n')
                ui.stdin.flush()
                for _ in range(100):
                    text = output_path.read_text(encoding='utf-8')
                    if 'Enter a question number to answer/change' in text:
                        break
                    time.sleep(.05)
                assert 'PRACTICE INSTRUCTIONS' in text, text
                with closing(sqlite3.connect(db_path)) as db:
                    correct = dict(db.execute('SELECT pq.position,q.correct FROM practice_questions pq JOIN questions q ON q.id=pq.question_id ORDER BY pq.position').fetchall())
                wrong = next(answer for answer in 'ABCD' if answer != correct[1])
                commands = (f'2\n{correct[2]}\n1\n{wrong}\n1\n{correct[1]}\n'
                            '3\n1\nE\n1\n\nr\ns\nn\ns\ny\n0\n')
                ui.communicate(input=commands.encode('utf-8'), timeout=10)
            text = output_path.read_text(encoding='utf-8')
            assert ui.returncode == 0, text
            assert f'Answer {wrong} saved for question 1.' in text
            assert f'Answer {correct[1]} saved for question 1.' in text
            assert f'Saved answer: {correct[1]}' in text
            assert 'Enter a question number from 1 to 2.' in text
            assert 'Enter one answer: A, B, C, or D.' in text
            assert 'Your current answer was kept.' in text
            assert 'Submission cancelled.' in text
            assert text.count('=== PRACTICE RESULT ===') == 1
            assert 'You answered 2/2 questions correctly.' in text
            waiting = text.split('Submission cancelled.', 1)[1]
            assert waiting.index('PRACTICE RESULT') < waiting.index('MAIN MENU')
            with closing(sqlite3.connect(db_path)) as db:
                assert dict(db.execute('SELECT position,selected FROM practice_answers').fetchall()) == correct
                score, submitted_at = db.execute('SELECT score,submitted_at FROM practices').fetchone()
                assert score == 2 and submitted_at is not None
            # The server rejects edits after submission, including after relogin.
            peer = Peer(port)
            try:
                wait_for_login(peer, 'editor')
                assert peer.ask('ANSWER PRACTICE 1 1 A') == '409 PRACTICE_CLOSED'
                assert peer.ask('SUBMIT PRACTICE 1') == '133 "2" "2"'
            finally:
                peer.close()
        finally:
            if ui and ui.poll() is None:
                ui.kill()
                ui.communicate()
            stop_server(server)


if __name__ == "__main__":
    for test in (test_text_protocol, test_sessions_results_restart, test_quoting_escape_and_validation,
                 test_activity_log_file, test_client_messages_and_default_port,
                 test_fifty_question_bank_and_upgrade, test_practice_wait_then_expire,
                 test_practice_select_and_change_answers):
        test()
        print(f"PASS: {test.__name__}")
    print("All text protocol integration checks passed.")
