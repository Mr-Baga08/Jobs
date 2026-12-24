# Running Jobs for a team

One Linux computer runs Jobs. Everybody else needs only Git, SSH and a browser, on Linux, macOS or Windows.

## A separate machine

Any 64-bit Linux computer or virtual machine with an SSH server will do. These sizes are our estimates, for ordinary unit tests:

| | Minimum | For a team of about 10, with agents |
|---|---|---|
| Processor | 2 cores | 4 fast cores. Each project runs one check at a time, so fast cores help more than many |
| Memory | 4 GB | 16 GB |
| Free disk | 20 GB | 100 GB on an SSD |
| System | systemd 254+, bubblewrap 0.8+, Git | Ubuntu Server 24.04 LTS |

1. Make a separate Linux account for Jobs, and run `loginctl enable-linger jobs`, so checks also work while nobody is logged in.
2. Reach SSH over your own network or a VPN, never openly from the internet, and allow signing in with keys only. For the internet, use
   [HTTPS](#over-https).
3. Build Jobs there, put your repositories next to it, and keep them up to date with `git pull`.
4. Run `jobs setup`. The page works only on the machine itself. From your own computer, use
   `ssh -L 8737:localhost:8737 jobs@build-server` with your own administrator key, start `jobs setup` there, and open the address it prints.
5. To open that page directly from your own computer at any time, let Jobs keep it open for that one address. It then asks for the
   password in `~/.local/share/jobs/page-password`; any user name will do. Save this as `~/.config/systemd/user/jobs-page.service` with your own
   addresses, then run `systemctl --user enable --now jobs-page`. Use it only inside your own network: the page is not encrypted.

   ```
   [Service]
   ExecStart=%h/jobs/bin/jobs setup --listen 192.168.1.10 --for 192.168.1.20
   Restart=always
   RestartSec=5
   [Install]
   WantedBy=default.target
   ```
6. Back up Jobs every night, as the next section explains.

On Ubuntu 23.10 and later, AppArmor may stop bubblewrap, and every check is then inconclusive. Allow it in
`/etc/apparmor.d/bwrap`, then run `sudo systemctl reload apparmor`:

```
abi <abi/4.0>,
include <tunables/global>
profile bwrap /usr/bin/bwrap flags=(unconfined) {
  userns,
}
```

## Several people on one Jobs

Everyone signs in over SSH with their own key and uses ordinary Git. Only the computer that runs Jobs needs Jobs.

The person who runs that computer is the **administrator**. We suggest a separate Linux account, here called `jobs`:

```
jobs setup                    # opens a page for all of this, and checks that the machine is ready
jobs allow ana ana.pub        # or type it: ana can now sign in, with this key only
jobs grant ana shop           # ana can now use the project shop; `jobs withdraw ana shop` ends it
jobs revoke ana               # no longer; her changes are kept
jobs people                   # who can sign in, and their projects
jobs activity shop            # who started, pushed, undid, dropped, combined or exported what, and when
```

Ana works on her own computer, alone or with agents, in a normal clone. Every change is a branch named `changes/NAME`:

```
git clone ssh://jobs@build-server/shop && cd shop
git switch -c changes/fix-total
git push origin changes/fix-total       # submits it, prints any warnings and starts a test
ssh jobs@build-server changes shop      # the outcome of each change
ssh jobs@build-server log 12 unit       # what the check named unit printed in run 12
ssh jobs@build-server help              # everything else she can do
```

- A new person has no projects. Grant them with `jobs grant`, or tick them on the settings page. To anybody without access,
  a project and its runs look as if they did not exist, over SSH, HTTPS, Git and the review page. After an upgrade from a
  Jobs without this rule, grant everyone their projects once.
- Only the owner of a change, or the administrator, can push to it, undo, update, submit or drop it. Everyone with access to
  the project can read it and build on it under another name.
- Pushing to any other branch is refused. Only the administrator can export a result, open a pull request, change the policy
  or add people.
- A key opens nothing but Jobs: no shell, no file transfer, no tunnels. `jobs allow` adds a line to `~/.ssh/authorized_keys`
  and leaves all other lines alone.
- After `update`, run `git pull`. After `undo`, run `git fetch` and `git reset --hard origin/changes/NAME`. For a target other
  than `main`, first run `ssh jobs@build-server start shop NAME --target BRANCH`.
- Each project tests one thing at a time, in its own queue; other projects test at the same time. All other commands can run at the same time.

### Over HTTPS

Where SSH is out of reach, people can use HTTPS instead, with a token as the password. `jobs token ana` prints one and replaces
her earlier one. Jobs keeps only a digest of it, and `jobs revoke ana` ends both her keys and her token.

```
git clone https://jobs.example.com/shop                              # asks for her name and token
curl --fail-with-body -u ana https://jobs.example.com/run -d 'combine shop'    # any command she could give over SSH
```

Jobs still runs no service of its own. nginx starts `jobs web` for each request, through `fcgiwrap` and the files in `web`:

1. Install `nginx` and `fcgiwrap`. Put the full path of `web/jobs.cgi` in place of `PROGRAM` in `web/nginx.conf` and
   `web/jobs-web.service`, and the address of the web server that does the HTTPS in place of `GATEWAY`.
2. Save them as `/etc/nginx/conf.d/jobs.conf`, `/etc/systemd/system/jobs-web.service` and `/etc/systemd/system/jobs-web.socket`.
3. Run `sudo systemctl enable --now jobs-web.socket` and `sudo systemctl restart nginx`.

Requests that did not come through that web server over HTTPS are refused.

## Review pages

The page of `jobs setup` shows each project's changes, their differences, results, logs and comments, and lets the
administrator comment and approve. The commands below also work for people who sign in over SSH or HTTPS, and they can
open the same review pages with their own link.

While the page [stays open](#a-separate-machine) (`jobs setup --listen ADDRESS --for ADDRESS`), a person asks for a link:

```
ssh jobs@build-server page           # or: curl -u ana https://jobs.example.com/run -d page  (curl.exe in Windows PowerShell)
```

The pages show what to do next, with the command that does the same beside it: how to clone a project and push a first
change, what a failed or conflicting change needs, an Approve button for others' changes, and Drop for your own. On your
first page you can add your own SSH key (`cat ~/.ssh/id_ed25519.pub` prints it, on macOS, Linux and Windows PowerShell)
and make a token for HTTPS. Git and the commands work the same from Windows with Git for Windows, and from macOS.

- The link works for 12 hours, from any computer that reaches the page. **Do not forward it:** whoever opens it is you.
  The page itself is plain HTTP inside the office network, so others on that network could read the link and what you see.
- You see only your projects. You can read them, comment and approve. The settings, `Test now` and everything else stay
  with the administrator, who uses the password from the `--for` computer only.
- `jobs revoke` and `jobs withdraw` end access at once.

## The review pages over HTTPS

To offer the page through a web server such as nginx on the same computer, with HTTPS in front of it:

- Put the public address, such as `https://jobs.example.com`, in `$JOBS_HOME/page-public-address`; links then use it.
- Forward to the `--listen` address and port and leave the `Host` header as nginx sets it by default.
- Make nginx connect from 127.0.0.1 (`proxy_bind 127.0.0.1;`) and send `X-Forwarded-Proto $scheme`, or `https` if HTTPS
  ends before nginx. The cookie is then marked `Secure`.
- Do not give 127.0.0.1 to `--for`: everything nginx forwards would count as the administrator's computer. Jobs never
  believes `X-Forwarded-For` or similar headers. So the settings page is never offered at the public address.

## Signing in with Zoho

At the public https address, people can sign in with their company Zoho account instead of a link.
Register Jobs in Zoho's API console as a server-based application, with the homepage `https://jobs.example.com` and the
redirect address `https://jobs.example.com/auth/zoho/callback`. Enter the client ID, the client secret and the company's
domains, such as `example.com example.org`, under Sign-in with Zoho on the settings page. The secret is kept in
`~/.config/jobs/zoho.env`, readable by the Jobs account only, and never shown again.

- Only an address that Zoho has verified, at one of those domains, gets in. Each sign-in lasts 12 hours.
- The first sign-in makes a person named after the address, such as `anil-kumar`, with no projects. Tick their projects on
  the settings page. A name that anybody used before is never handed to somebody else.
- Jobs asks Zoho itself, over https, for proof of who signed in (OpenID Connect with state and PKCE), and checks that the
  proof comes from Zoho's server for that person's region, is meant for Jobs, and has not expired.
- `jobs revoke` ends a person's sign-in. A colleague whose Zoho account is closed can no longer sign in; revoke them as well to end a sign-in that is still open.

## Showing results in Plane

Fill in Plane on the settings page: its address (https), the workspace and an API key, which Plane makes under Profile
settings, API tokens. The key is saved for the Jobs account only and never shown again. **Test** checks all three.

Then name a change after its work item, such as `proj-12-new-header` for PROJ-12. Each time its state changes, Jobs
updates one comment on that work item: submitted, included, failed, conflict, landed, who approved it, and a link to it.
Jobs only writes to Plane and never takes a result from it. If Plane cannot be reached, the activity list says so.

`jobs plane RUN WORK_ITEM` shows one run on a work item by hand. Running it again updates that comment, also after a lost
reply. The settings are kept in `~/.config/jobs/plane.env`, which must be private (`chmod 600`):

```
PLANE_BASE_URL=https://plane.example.com
PLANE_WORKSPACE_SLUG=my-team
PLANE_API_KEY=...
NGROK_USERNAME=...      # these two only if a web login, such as ngrok's, protects the address
NGROK_PASSWORD=...
```

