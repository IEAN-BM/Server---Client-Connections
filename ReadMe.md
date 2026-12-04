# C Verification System (POSIX TCP Socket)

A lightweight, multi-threaded C client-server identity verification system. The server handles concurrent client connections over TCP, authenticates credentials against a local text file, and verifies identity using randomized security questions.

---

## 1. Environment Tweaks & Configuration

### Scenario A: Running Client & Server on the **Same Machine** (Local Simulation)
* **`server.c`**: Binds to `INADDR_ANY` (default) or `127.0.0.1`.
* **Client**: Run `./client 127.0.0.1`.

### Scenario B: Running Client & Server on **Different Devices** (LAN)
1. **Find the server's name**: On a Mac, run `scutil --get LocalHostName` on the server machine and add `.local` (e.g., `My-MacBook.local`). The name stays the same when the IP address changes.
2. **`server.c`**: Must bind to `INADDR_ANY` (listening on `0.0.0.0`).
3. **Client**: Run the client with that name:
   ```bash
   ./client My-MacBook.local
   ```
   To run plain `./client` instead, set `DEFAULT_SERVER` at the top of `client.c`
   to the name once and recompile.

   If the name cannot be found (some networks block `.local` names, and Linux
   needs Avahi), use the server's IPv4 address from `ifconfig` / `ip a` / `ipconfig`.
4. **Firewall**: Ensure port `8080/tcp` is allowed on the server host:
   ```bash
   sudo ufw allow 8080/tcp
   ```
   If the client is on a different network, a private LAN address will not be
   reachable from there. You will need a public endpoint and TCP port forwarding
   on the server's router; some ISPs use CGNAT, which prevents inbound connections.

---

## 2. Compilation & Execution Commands

### Step 1: Compile
Run in terminal on respective machines:

```bash
# Compile Server (requires POSIX threads library -lpthread)
gcc -o server server.c -lpthread

# Compile Client
gcc -o client client.c
```

### Step 2: Run Server
In the server terminal window:
```bash
./server
```

### Step 3: Run Client(s)
In separate client terminal windows (or remote devices):
```bash
./client My-MacBook.local
```
Use `./client 127.0.0.1` for a same-computer test.

---

## 3. Accounts

After connecting, type one of these (upper or lower case):

* **`CREATE`**: Choose a username and password, and answer three security questions. Then reconnect to log in.
* **`LOGIN`**: Enter your username and password, then answer the security questions in random order.

Accounts are saved in `users.txt`, in the directory the server is started from, one per line:

```text
username|password|answer1|answer2|answer3
```

Usernames and passwords can be up to 31 characters, and answers up to 63. Fields cannot be empty or contain `|`.

**Passwords and answers are stored and sent as plain text.** Do not use real ones. `users.txt` is ignored by Git.
