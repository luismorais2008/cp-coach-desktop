# CP Coach (Linux desktop)

A competitive programming training app that runs in its own desktop window. It plans your
daily practice, keeps hard techniques fresh with spaced repetition, gives you timed Codeforces
problems around your level, keeps a problem journal with flashcards, and tracks your progress.
It also has an AI control panel that blocks AI tools while you practise or simulate a contest.

The interface is in Portuguese. Everything runs locally; your data stays on your machine.

## The tools

The app has six tabs. The first time you open it, **Início** walks you through three first
steps: set your Codeforces handle, pick the techniques to keep fresh, and set this week's goals.

The app can stay open for days: when the date changes, the tools are reopened by themselves so that they show the new
day and write new work to it. This waits while you are typing, for a tool where you wrote text that is not saved yet, and while a CF Trainer problem or contest is running.

### Início (home)

Your plan for today, in order: upsolving from your latest contests, technique sessions,
CF Trainer time, contest simulations, flashcards and journal entries.

**Upsolving** lists the unsolved problems of your contests of the last 21 days, up to 300 above
your Codeforces rating. A problem with no official rating yet gets an estimate ("≈1700
(estimado)") from the share of the round's official contestants who solved it; problems
estimated harder, or from a kind of round the estimate does not cover, sit in a collapsed
"Acima do teu nível" list and are never required. "Resolver no CF Trainer" opens the problem
and starts it as a timed Trainer problem. A problem solved there (in time or late) leaves the
list at once and cannot be started from it again, so it counts once. The estimate was fitted on 250 past rounds (94% of
estimates within 200 of the official rating on rounds left out of the fit) and corrects itself
as official ratings come out.

With your AtCoder user name set, the AtCoder rounds (ABC, ARC, AGC) you submitted in are listed
the same way, with the estimated Codeforces rating described under CF Trainer, and count
towards that day's CF Trainer goal like a Codeforces round.

An official Codeforces round counts towards that day's CF Trainer goal, with its length and the
problems you solved in it.

When every goal of the day is met, Início says so and puts the list away until tomorrow ("Ver a
lista de hoje na mesma" brings it back).

**Ratings are hidden by default.** Your Codeforces rating, the Trainer's internal rating and
their changes are shown only after "Mostrar ratings" (in Estatísticas or CF Trainer; one switch
for the whole app, saved with your data). Without them, Estatísticas opens on the weeks' work
and CF Trainer shows this week's solving time and the problems at your level or above. Problem
ratings are always shown.

Below it are the weekly review and the weekly goals (technique exercises per day, Trainer
minutes, simulations). You set next week's goals until the Sunday before; after that they are
locked. Weeks without their own goals repeat the most recent ones. A week can also be marked as
reduced load (reviews only, or techniques paused).

Codeforces contests and 3-problem CF Trainer contests count automatically as simulations;
others (VJudge, on paper) you add with **+1 feita**.

### Técnicas (spaced technique practice)

A list of hard techniques you want to keep fresh (sparse table, LCA, centroid decomposition…).
Each one goes through a fixed cycle:

1. **First pass:** a direct problem.
2. **Review 1:** a new problem, 4 days later.
3. **Review 2:** a harder problem, 10 days later.
4. **Blind rewrites:** every 21, 35 and then 60 days, forever.

The intervals are configurable. The next session is scheduled from the day you actually did the
previous one. If you mark a session as "consultei apontamentos" (I checked my notes), the next
one comes at a third of the interval and the rewrite does not level up. Each day takes at most
the number of technique exercises in your weekly goals; the rest waits, reviews first.

A session you close without ticking its problems still counts as work on the day you closed it,
whether or not that day had a technique goal: the estimate of the problems left unticked (45
minutes if the session has no problems). A problem ticked later counts on its own day instead.

**Rhythm.** By default there is one technique session per week (Saturday, 120 minutes), and on
that day it replaces problem solving: the day has a technique goal and no CF Trainer goal, and the
other six days have no techniques. Sessions that fall due during the week wait for the session
day and are not shown as late; they only become late if a session day goes by without them, so
in practice short intervals round up to the next session. Definições › "Ritmo de treino" sets
the weekday and the minutes, or switches to "Todos os dias" (some technique time every day).
The rhythm gives the goals of weeks that have none of their own; weeks you already planned keep
their goals unless you press "Aplicar aos objetivos semanais", which rewrites the technique
column of the weeks that can still be edited.

For each session the app proposes problems from the USACO Guide and cp-algorithms pages matching
the technique name and, if you give tags, from Codeforces. It skips problems you already solved
on Codeforces or CSES. Matching is by name, so check the proposals under "Procurar problemas".

**Mapa (USACO Guide).** The "Mapa" sub-tab lists the Gold, Platinum and Advanced modules of the
USACO Guide (91; Bronze and Silver are left out) with a state each: mastered (its cycle reached
the blind rewrites), learning, to confirm, in the plan, not rated, or out.

- **Diagnostic.** A module with two or more of its Codeforces or CSES problems already solved is
  suggested as "sei programar de memória". For the others, one click says what you know: never
  saw it, know the idea, can code it from memory, or not wanted. "Can code it from memory" is
  provisional: the module gets one blind rewrite, and if you needed your notes it starts the
  normal cycle at the first pass.
- **Plan.** "Começar o plano" keeps one module waiting for its first pass and one waiting to be
  confirmed; the next enters when that one is done, on the first day with technique time and
  room. Order: high and medium priority before low, Gold before Platinum before Advanced, common
  topics first, never seen before half known. "Começar já" starts a module at once.
- **Priority** (alta, média, baixa) is a built-in estimate of how common the topic is in
  ICPC-style contests, not a measurement, and can be changed per module.

A technique you already have covers a module when its problem pages include the module's page.
The lists of module problems used for the suggestion are built into the app, so they do not
follow later changes to the Guide.

The tab also has a calendar view and the training rules: write each technique from scratch
without templates or AI, stress-test before asking for help, and keep a list of typical bugs.

**Timed blind rewrite.** "Começar com cronómetro" on a blind-rewrite card, or "Reescrever agora"
on any technique past its first pass, on any day, starts a stopwatch that is stored with the
technique (`rw`), so it keeps counting while the app is closed. Only one runs at a time. At the
end you say whether the first submission was accepted and whether you used your notes, and can
write the bug in one line (it joins the technique's typical bugs). The log entry keeps the minutes
(`min`), `ac` and `nt`. The technique's target is the time of its first clean rewrite (no notes,
accepted first time). A rewrite with notes, failed at the first submission, or far over the target
(more than 1.5 times and at least 5 minutes over) comes back at a third of the interval without
levelling up. On a technique in maintenance a manual rewrite counts as its next rewrite, dated
from that day; before maintenance it is recorded as an extra and the cycle is untouched. A timed
rewrite counts its measured minutes toward the day and week, where an untimed one counts 25. The
old "Sessão feita" buttons still work without the stopwatch. Estatísticas lists the times per
technique.

**Recognition drill.** The "Reconhecer" tab shows a problem of one of your techniques without
naming the technique: you read the statement, say the technique and the key idea, then reveal it
and mark "Acertei" or "Falhei". No coding, ten problems at a time, on any day, outside the
exercise budget. The problems are those of each active technique past its first pass, both its
own list and the ones its search found; at least two such techniques are needed. A missed problem
returns after 2 days, a recognised one after 7, 21 and then 60 days. "Não é desta técnica" leaves
a wrongly matched problem out of the drill. Results are stored per problem in `rec.c` of the
Técnicas data (technique, streak, next date, right and total answers); the tab lists the hit rate
per technique, weakest first, and "Hoje" says when problems are due. What you type as your answer
is not stored.

**Test drill.** "Fazer um drill de testes" on "Hoje", on any day, picks a problem solved in the CF
Trainer in the last four weeks that was not drilled yet, preferring one that had wrong
submissions, and starts a stopwatch (stored in `drill.cur`, so it survives closing the app) while
you write a generator of small cases and a brute force; the target is 30 minutes. At the end you
tick what got done: generator, brute force, both agree with the accepted solution on 1000 cases.
The app runs nothing; it records the time and the ticks in `drill.log`. The measured minutes count
toward the day and week as technique time. On the weekday chosen next to the button (Thursday by
default, or never) the drill is highlighted on "Hoje". A drill and a timed rewrite cannot run at
the same time. In the CF Trainer, a problem done alone that had wrong submissions is followed by
one more question: how you found the bug (reading the code, a test made by hand, generator plus
brute force, not found) and, optionally, in how many minutes; the answer stays on the history row
(`bug`, `bugMin`). Estatísticas lists the last drills and, per way of finding the bug, how often
and the median minutes.

### Contest review

After a contest ends, "Início" shows a card for it: the problems in the order they were accepted,
the minute of each acceptance, the time spent on each, the wrong submissions before it, the
problems tried and not solved, and the minutes left after the last acceptance. It asks for one
sentence: what you would do differently. Contests are Codeforces rounds of the last two weeks
(official, out of competition or virtual on your own; from any of your accounts), AtCoder rounds
(ABC, ARC, AGC) with a submission of yours during the round, and contests of three problems of the
CF Trainer. "Não rever este" dismisses one. The review keeps its numbers
(`crev` in `cpcoach.v1`; dismissed ones in `crskip`), is listed in Estatísticas, where the sentence
can be corrected, and the last three sentences are shown on "Início" (opened by itself when a
round or a dated contest is within a day) and next to the CF Trainer's "Começar Contest Virtual"
button. Contests added by hand have no card, and neither have AtCoder rounds done as virtual.

### Goals

"Início" has a closed "Objetivos" line. Opened, it lists the five goals the training serves, most
important first (non-classic problems up to about 2100, recognise classic techniques, contest
strategy, code known solutions fast, generate adversarial tests), each with what was done for it
in the last 7 days: CF Trainer problems, problems answered in "Reconhecer", contests reviewed,
rewrites, test drills. A goal with nothing done is marked and gets a button to its tool. The
wording and the order can be changed in Definições (`goals` in `cpcoach.v1`: `o` the order, `t`
the changed texts; stored only when changed); the count follows the goal. Recognition answers are
dated from this version on (`a` in `rec.c`), so earlier ones are not counted.

### Routine

A daily routine can be kept in Definições, "Rotina": periods of the year (from, to, which of five
routines: Aulas, Livre, Exames, Época de equipa, Férias e descanso) and the week of each routine
as plain text. A line of weekday names (`Seg Ter Qua Qui Sex`) starts a section, a line starting
with a time (`14h20 CP: um problema difícil`) is a block that lasts until the next one, `15h20 -`
in a later section removes a block set by an earlier one, and a line starting with `#` is a rule.
Once there is a period, "Início" has a closed "Rotina" line with the period, the block of the
moment and the next one; opened, it lists the day and the rules. Blocking and the CF Trainer are
not affected. A week with no goals of its own takes them from the routine, each day from the period
its date falls in: only blocks starting with `CP` count, for their length, by the first of these
words in the text: `problema`, `upsolving` (CF Trainer minutes); `Técnicas`, `reescrita`,
`Reconhecer`, `drill` (Técnicas minutes); `concurso` (one simulation). A week no period covers
repeats the last one set, as before; "Preencher pela rotina" in the week's editor puts the
routine's goals back. The goals the routine gave a week are kept with it once the week is over (`rtg` in
`weeks`, written while it is the current week), so changing the routine later does not change the goals of past weeks. The Técnicas scheduler reads the same goals (`rtTec`), so a day's sessions
follow what "Início" shows for it. On "Início", the weekly review, "Esta semana" and "Próxima semana" are
closed sections with their totals in the title. Nothing is built in; the routine is part of the user's data
(`routine` in `cpcoach.v1`: `p` the periods, `w` the texts, `off` when hidden).

### CF Trainer

Timed practice on random Codeforces problems around an internal Elo-style rating (K = 32).

- **Novo treino:** generates 3 problems of different difficulty (below, at and above your
  rating). With your handle set, problems you already solved are excluded.
- Solve one at a time with a time limit, or start a **virtual contest** with all 3.
- A problem not solved in time is listed as effort ("40 min de esforço · por resolver") with a
  link to upsolve it, not as a failure.
- When the time ends you can keep going: the extra time counts as trained time, and every 15 extra
  minutes the Trainer asks "Tiveste uma ideia nova?". "Não, termino" ends the problem as not solved
  and points to the editorial; extra time is not counted once the question has waited 5 minutes for an answer. A problem
  accepted after its limit reads "resolvido em 62 min (limite 45)". For the rating it scores
  0.6 × limit ÷ time taken, times 0.85 per wrong answer: 0.6 just past the limit (what a solve at
  the limit is worth), 0.3 at twice the limit. For the automatic time limits it still counts as not
  solved in time.
- After the limit, **Parar por hoje** puts the problem on hold: today's time is recorded (rated as
  not solved in time), and "Continuar" above the generator resumes the clock on any later day. Each
  further part gets its own row with that day's time and no rating change; once accepted it reads
  "resolvido em 95 min (limite 45, em 2 dias)" and that row adds the late score, by the total time (not if it was accepted while on hold: that
  work was off the clock). One problem can be on hold at a time; "Largar"
  takes it off hold.
- A problem left open overnight without "Parar por hoje" (the clock stops by itself 5 minutes into an
  unanswered question) and carried on the next day keeps one row with the whole time, but Início gives
  each day its own minutes: 80 yesterday and 20 today count as 20 today. The Trainer's "Esta semana" does the
  same across weeks: 80 on Sunday and 20 on Monday count as 20 for the new week.
- A virtual contest counts once for the minutes of Início, Estatísticas, Definições and the Trainer's
  "Esta semana": the time it took (kept on its rows as `cdur`), not the sum of the times of its three
  problems, which are all measured from the start of the contest. For contests done before this, the
  time from the start to when it was ended is used, and never more than was counted before.
- After each problem done alone, one click answers "O que mais te travou?": Ideia, Conhecimento,
  Implementação or Nada. The answer is kept on the history row (`stuck`) and summed up under the
  rating; it changes nothing else. The question disappears after 12 hours.
- **Problema de fora do problemset** takes a problem that Codeforces' list does not have: paste its
  statement and its editorial (without reading it; the field hides the text) and the app estimates
  the difficulty. The monitor asks the model `gemma4:12b` in [Ollama](https://ollama.com) on this
  computer for three marks from 1 to 10 (idea, knowledge, implementation), with the prompt, text
  cleaning and settings of the rating-drift study (`pilot2.py`, variant "marks"; temperature 0,
  seed 0), and the rating is 208 + 103 × idea + 159 × knowledge + 113 × implementation, fitted on
  problems of 2024-2026. The problem is listed as Fácil, Médio or Difícil for your rating and
  "Começar" runs it like any other, with the same clock and rating rule. It is an estimate: in the
  study it was off by about 280 points on average. The texts are not stored. This needs Ollama
  running with the model (`ollama pull gemma4:12b`); the rest of the app works without it. During
  a "sem IA" or contest session the monitor terminates Ollama, so evaluate problems outside them.
- A later version of a problem ("(Hard Version)", "(Medium Version)") is given like any other. While
  you have not solved the version before it, the running problem and the virtual-contest list show
  a link "versão mais fácil: 2258B1". It is only a link: the timer, the result and the rating
  change stay with the problem given. Pairs are read from the names, within one round.
- **Recomeçar** resets the rating and starts an empty history, but archives the old results
  instead of deleting them: the minutes you trained still count on Início. "Anular recomeço"
  brings everything back until the next result is recorded.
- **Time limit:** with "automático" ticked (the default) each difficulty has its own limit,
  starting at 35, 45 and 60 minutes. Once a difficulty has 8 results solved one at a time, its
  limit moves towards the time in which you solved 75% of them plus 25%, at most 5 minutes
  per result, between 20 and 90 minutes. Untick it to use one fixed limit for all three.
- Mark the result yourself (**Resolvi**, **Desisto**, **+1 WA**) or let it check your
  submissions on Codeforces.
- **Filters:** contest type, contests from a given date or contest number, and Codeforces tags.
  Once problems are loaded, a "sugestão" appears under the contest number: the highest number, in
  steps of 50, that still leaves at least 80 unsolved problems for each of the three difficulties.
  Recent rounds share a more homogeneous rating scale. Clicking it fills the field; it is never
  applied by itself.
- The problem or virtual contest in progress is saved with the rest of the data, so its timer keeps
  running if you close the app and is shown again when you reopen it.
- **Começar ou retomar um problema específico:** start the timer on a problem you name (`2249B` or
  its address), with a difficulty and, optionally, the minutes you already spent on it. A problem
  already solved (a solved row in the Trainer, or accepted on Codeforces by your handle) is refused.
- **AtCoder problems:** a share of the generated problems (10% by default, set in Definições; 0
  turns it off) comes from AtCoder's ABC, ARC and AGC rounds. Each one is shown with an estimated
  Codeforces rating ("≈1700"), and that estimate decides its difficulty card and the rating
  change. The estimate is `690 + 0.78 × difficulty`, where the difficulty is the one published by
  [AtCoder Problems](https://kenkoooo.com/atcoder/); it is a line through three reported
  equivalences, was not validated, and can be off by a few hundred points. With your AtCoder user
  name set, problems you already solved are left out and "verificar submissão" looks for your
  submission through AtCoder Problems, which copies submissions from AtCoder with some delay.
  Tag filters choose Codeforces problems only. The minimum date applies to AtCoder rounds too, and
  so does the minimum contest number, as the day that Codeforces contest began. AtCoder Problems at times refuses its lists to a
  page (no CORS header); the local monitor then fetches them (`/atcoder/resources/`, kept for an
  hour). If neither way works, the problems come from Codeforces.
- **Weak tags:** in about half of the generated sets, one of the three problems is taken from one
  of your weakest tags (up to five, the ones Estatísticas lists first), never the same tag as the
  previous time. Nothing marks which problem it is. With a tag filter of your own, or before
  Início has read your Codeforces data, the choice is the ordinary one.
- A history table shows each problem, result, time and rating change. A row that repeats a
  problem an earlier row already has as solved is marked "repetido" and has a "remover" button:
  it deletes that row and takes its rating change out of the rating and of the rows after it. The
  removal is remembered (`removed`), so a sync with another computer does not bring the row back.

### Diário e flashcards (journal and flashcards)

Pick a problem you solved in the last 14 days and write down what is worth remembering:
the statement in your own words, key idea, solution sketch, complexity, where you got stuck,
pitfalls, takeaway, related problems and code.

Each entry with a key idea becomes a flashcard ("How is this problem solved?"), and you can add
extra cards. Cards are reviewed with spaced repetition: the ones you get right come back at
longer and longer intervals.

Solved problems are imported under **Contas e importação**:

| Source | How |
|---|---|
| Codeforces | Directly from the public API using your handle (last 500 submissions, with dates). |
| VJudge | Open your accepted-submissions data page, copy all the text and paste it (last 100 accepted, with dates). |
| CSES | Log in, open the problem set page, copy the whole page and paste it. CSES shows no solve dates, so the first import is undated; later imports date new problems on the day they first appear. |

### Estatísticas (statistics)

- Codeforces rating chart with **recessions** (drops of at least a configurable number of
  points from a peak) and periods you annotate to explain them.
- Weaknesses by Codeforces tag across your contests and your CF Trainer problems (there, solved
  means solved within the time limit).
- Weekly goal completion over the last weeks, and your weekly reviews.
- Months and years: hours of techniques and of problem solving, problems, simulations and
  problems solved on Codeforces, for the last 12 months with activity and for every year.
- The CF Trainer internal rating over time.
- Contests: results of the contests you record (for example yearly MIUP or SWERC entries).

### Definições (settings)

Your Codeforces handle (used by every tab; only public data is read, no password), your AtCoder
user name and the share of CF Trainer problems taken from AtCoder, default
daily technique minutes and flashcards, the recession threshold, the CF Trainer starting
rating, yearly contests to pre-create (e.g. `MIUP, SWERC`), the theme (dark or light, kept with
your data), and the data file.
The app's icon follows the theme: the page's own icon (browser tab) and the window's at once; the
menu and dock icon is replaced by the window when the theme changes, and the desktop may keep
showing the previous one until the next login. Without the Qt window (`--browser`) the installed
icon is not changed.
Settings specific to one tool (review intervals, Trainer time limit, journal imports) live
inside that tool.

**Several Codeforces accounts.** Under the handle, "Outras contas do Codeforces" keeps your other
handles. "Usar esta" makes one of them the active handle and moves the previous one to the list;
nothing else changes, because the Trainer rating and history, Técnicas and the Diário belong to you
and not to a handle.

- The active handle gives the Codeforces rating graph and the contest list.
- All handles together decide what is already solved (the CF Trainer, Técnicas, the Mapa, the
  Diário import, upsolving and the weak tags) and whether a submission was accepted, so a problem
  submitted from an account that is not the active one still counts.
- The handles are kept in your data file (and in your own Firebase when sync is on). Only public
  Codeforces data is read, one request more per extra account, and nothing is written there.

**Ficheiro de dados** exports and imports copies of your data. In the native window, exporting
opens a "Guardar como" dialog (up to 32 MiB per download).

## Requirements

- Linux. The installer targets Ubuntu/Debian; tested on Ubuntu 22.04 (newer releases are untested).
- To build: a C++20 compiler, CMake, Ninja, nlohmann/json, cpp-httplib, OpenSSL and SQLite.
- Native window: Qt 6 with Qt WebEngine. Without it the app opens in your browser.
- AI block: a normal user account with `sudo` (or `pkexec`) access, and nftables for the strict mode.
- Problems from outside the problemset (CF Trainer): [Ollama](https://ollama.com) running on this
  computer with the model `gemma4:12b`. Not installed by `install.sh`; nothing else needs it.

## Install

Extract the archive (or clone the repository) to a permanent folder, then:

```sh
cd cp-coach-desktop
./install.sh
```

Run it as your normal user, not as root. On Ubuntu/Debian the installer:

- installs the missing packages (compiler, CMake, the libraries above, Qt 6 WebEngine, `nftables`,
  `wmctrl`);
- compiles the program into `build-release/` (a few minutes the first time);
- adds a "CP Coach" menu entry, icons, and an autostart entry that opens CP Coach at login (a
  session that was still active continues);
- installs a root-owned helper at `/usr/local/lib/cp-coach/cp-coach-hosts-helper`;
- adds a sudo rule (`/etc/sudoers.d/cp-coach`) limited to that helper's fixed verbs.

On other distributions, install the build requirements yourself before running it.

Installing is optional: you can build the program yourself (see [Source code](#source-code)) and
run `build/cp-coach`, but without the installer the AI network block is unavailable.

The installer refuses to run while a session is in progress.

To update: end the session, close the app, wait about a minute, replace the program files with
the new version (keep `cp-tools-data.json` and `cp-coach-blocker.json`) and run `./install.sh` again.

Coming from the Python version: the data files are the same and stay where they are. The first
time the C++ program runs it copies both, as it found them, to `backups/antes-do-cpp/`, and
does not start if it cannot make that copy.

## Run

Open **CP Coach** from the menu, or:

```sh
build-release/cp-coach
```

| Option | Effect |
|---|---|
| `--browser` | Open in your browser instead of a native window. |
| `--serve-only` | Only start the local server; the address is printed in the terminal. |
| `--port N` | Use port `N` for the local server (default: a free port). |
| `--root DIR` | Use `DIR` as the app folder (the page and the data files). |

Only one window runs per user: launching the app again raises the existing window.

`--port` only takes effect when the background monitor is not already running; otherwise the
running one is used at its own address, which is printed.

## Data and sync

| File | Contents |
|---|---|
| `cp-tools-data.json` | All your training data. Put your existing file in this folder. |
| `cp-coach-blocker.json` | AI-control sessions, violations, the allowed-site list. Treat as private. |
| `~/.local/share/cp-coach/webview` | The window's browser storage. Local to each machine; kept on uninstall. |

The local files are always the working copy, so the app works with no Internet. To use the same
data on several computers, turn on Firebase sync (below).

### Firebase sync (optional)

With sync on, the training data and the list of finished AI-control sessions are also stored in
your own Firebase Realtime Database. The app downloads on open, uploads a few seconds after each
save, and checks for changes from other computers every 30 seconds.

One-time setup in the [Firebase console](https://console.firebase.google.com):

1. Create a project (the free Spark plan is enough; Analytics is not needed).
2. **Build > Authentication > Sign-in method**: enable **Email/Password**. Then in **Users**, add
   one user with your email and a password.
3. **Build > Realtime Database > Create database**, in locked mode. Copy its URL, for example
   `https://my-project-default-rtdb.europe-west1.firebasedatabase.app`.
4. In the database's **Rules** tab, publish:

   ```json
   {
     "rules": {
       "users": {
         "$uid": { ".read": "$uid === auth.uid", ".write": "$uid === auth.uid" }
       }
     }
   }
   ```

5. **Project settings > General**: copy the **Web API key**.

Then on each computer, open the AI control panel, expand **Sincronização**, fill in the database
URL, the Web API key, the email and the password, and press **Ligar**.

How it behaves:

- **Merging.** If two computers changed the training data since they last agreed, the changes are
  merged with the same rules the app uses for its data file. Where both changed the same field,
  the computer doing the merge keeps its own value and says so in the panel.
- **Backups.** Before sync replaces `cp-tools-data.json`, the previous version is copied to
  `backups/` (the last 14 are kept).
- **Sessions.** Finished sessions from every computer appear in one history, labelled with the
  computer's name. A session can only be changed by the computer that ran it. The active session,
  the allowed-site list and the idle mode stay per computer.
- **Strict sessions.** During a restricted session with **Só sites permitidos**, sync is paused,
  because the firewall cuts the database. It catches up when the session ends.
- **Credentials.** The password is not stored. `~/.config/cp-coach/sync.json` (mode 600) holds the
  database URL, the Web API key and a refresh token. **Desligar** removes the key, the email and
  the token from it, and leaves both the local files and the database untouched.

Don't combine sync with Syncthing on the same folder.

Without sync, nothing is sent to third parties. The app only talks to Codeforces (public API), to
the sites it proposes problems from and, with sync on, to your Firebase project.

### Phone reader (optional, Android)

`android/` holds a small Android app, "CP Coach Leitor", to read CF Trainer problems on the phone before you solve them
on the computer. It needs Firebase sync to be set up, and it is optional: if you never open it, CF Trainer behaves
exactly as before.

- **Mais 3 problemas** picks one easy, one medium and one hard problem with the CF Trainer rules (your rating, your
  filters, unsolved only) and adds them to a queue stored with your training data. There is no limit; press it again
  for more. Queued problems never change.
- Statements are saved on the phone as soon as they are queued, so they can be read offline.
- **Filtros** edits the same filters as CF Trainer (contest type, date, contest number, tags); a change on the phone
  shows up on the computer and the other way round.
- On the computer, **Gerar problemas** fills each difficulty with the oldest queued problem of that difficulty and
  marks it "da fila"; difficulties with nothing queued get a random problem as usual. A problem leaves the queue only
  when you start it (alone or in a virtual contest), so the others stay for later, including other days.
- The phone app has no timer and never changes your rating or history.

Build and install (needs JDK 17 and the Android SDK; set `sdk.dir` in `android/local.properties` or `ANDROID_HOME`):

```sh
cd android
./gradlew assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk   # or copy the APK to the phone and open it
```

Sign in with the same database URL, Web API key, email and password as on the computer. The password is not stored.
Update the computer to this version first: an older CP Coach drops the queue the next time it saves.

## AI control

A small collapsible panel lets you choose how you are training:

| Mode | AI block | How it ends |
|---|---|---|
| **Prática com IA** | Off | After the minutes you set, or any time. |
| **Prática sem IA** | On | After the minutes you set, or any time. |
| **Contest** | On | After the minutes you set. Ending early requires typing `TERMINAR CONTEST` and is logged as a violation. |

Every session is timed and logged (start, end, duration, how it ended). The mode cannot be
changed while a session runs.

### Network option

In **Prática sem IA** and **Contest**, choose one before starting:

| Option | What it does |
|---|---|
| **Só sites permitidos** (default) | Browsers only open the sites on your allowed list, and an nftables firewall limits your user's traffic to those sites, the local network and loopback. Connections already open to other destinations are cut. |
| **Pesquisa web permitida** | Blocks a list of known AI sites and APIs and keeps web search. Weaker: an AI site that is not on the list can still answer. |

Use **Só sites permitidos** for real contests. Every new session starts with it selected.

### Contest sessions that start by themselves

While the CP Coach window is open, a **Contest** session with **Só sites permitidos** starts
without you asking, for the time the contest still has:

- **A round you announced.** Início shows the next Codeforces round and the next AtCoder round
  (ABC, ARC, AGC; read from AtCoder's contest page by the monitor), each with a "Vou participar"
  button. Press it and the session starts when the round does.
- **Your first submission.** Without the button, the session starts when CP Coach sees your first
  submission in a running Codeforces round or virtual participation (it checks every 3 minutes).
  Codeforces does not publish who is registered, so nothing can be seen before that. With your
  AtCoder user name set, the same holds for a running AtCoder round, later still, because the
  submission has to reach AtCoder Problems first.

A contest that already had a contest session, started by you or by CP Coach, is left alone: if
you end it early with `TERMINAR CONTEST`, it is not started again. If a round you announced is
postponed, the announcement follows the new time. Contests on sites other than Codeforces and
AtCoder are not detected; start those sessions yourself.

- **Allowed list:** edit it under "Sites permitidos" while no session is running, one host per
  line (`*.` prefix allowed). It starts with Codeforces, AtCoder, AtCoder Problems (`kenkoooo.com`), CSES, CodeChef, Kattis, VJudge,
  LeetCode, USACO Guide, CP-Algorithms, cppreference, cplusplus.com and docs.python.org. Google,
  Stack Overflow and YouTube are not on it.
- **Cost of the strict option:** anything running as your user (`pip`, `npm`, `git push`, editor
  extensions, chat apps) loses access to sites outside the list until the session ends.
- **Searching in Pesquisa web permitida:** in Chrome, search from the address bar (Google
  Web-only results). In Firefox, Google is blocked; open `https://noai.duckduckgo.com/html/`.
- **Restart your browser** after a session starts and after it ends, so it loads and drops the policies.

### What runs during a restricted session

- **Hosts:** known AI sites and APIs point to `0.0.0.0` / `::` in a marked `cp-coach` block in `/etc/hosts`.
- **Browser policies:** Chrome/Chromium, Brave, Edge and Firefox get managed policies that turn
  off DNS-over-HTTPS and HTTP/3, block AI URLs and Google AI Mode, and (strict option) allow
  only the listed sites. Previous policy files are restored when the session ends.
- **Tampering:** removed hosts entries, policies or firewall rules are put back within about a second.
- **Browser history:** Chrome, Chromium, Brave, Edge, Vivaldi, Opera and Firefox histories are
  checked for AI visits during the session and again about 15 s and 60 s after it ends.
- **Processes:** about every second it stops AI terminal agents and desktop apps of your user
  (Claude Code, Devin CLI, Codex, Gemini CLI, Aider, Copilot CLI, Ollama, Cursor, Jan and
  similar). Unsaved work in those processes can be lost.

Closing the window does not end a session: monitoring continues in the background, and reopening
the app reconnects to it.

### Emergency exit

You can always get out as administrator:

```sh
sudo /usr/local/lib/cp-coach/cp-coach-hosts-helper remove
```

This is recorded in a root-owned journal (`/var/lib/cp-coach/emergency-journal.json`) and the
session is marked as interrupted. Killing the monitor or suspending the computer for more than
10 s does not lift the block; the gap is logged and the session is marked as broken in the log.

### Limits

This is a self-control tool, not an anti-cheat system:

- root can undo every layer and delete the journal;
- **Pesquisa web permitida** is an incomplete block list, and it does not stop direct-IP access or renamed CLI tools;
- in the strict option, sites that share IP addresses with an allowed site stay reachable from
  the terminal, and local models, LAN proxies and other devices are not covered;
- a visit the browser blocks is usually not saved to history, so blocked attempts may not be logged;
- private-window or deleted history cannot be detected;
- nothing is checked while the computer is off or you are logged out;
- screen sharing and screen capture are not detected.

## Uninstall and recovery

End the session, close the app, then:

```sh
./uninstall.sh
```

It closes your CP Coach processes and removes the hosts block, browser policies, firewall, helper,
sudo rule, menu entry, autostart entry and icons. Your data and shared system packages are kept.
With a restriction active it warns and records an emergency exit. The emergency journal is kept
unless you pass `--purge`. It is safe to run more than once.

To remove only the firewall table by hand: `sudo nft delete table inet cp_coach` (the monitor
puts it back while a restricted session is active).

## Files

| File | Purpose |
|---|---|
| `cp-tools.html` | The training app (all six tabs). |
| `cp-coach-panel.html` | The AI control panel injected into the page. |
| `src/`, `tests/`, `CMakeLists.txt` | The C++ program and its tests. |
| `install.sh`, `uninstall.sh` | Installer and uninstaller. |
| `android/` | The optional phone reader. |
| `cp-coach.png`, `cp-coach.svg`, `cp-coach-light.png`, `cp-coach-light.svg` | App icon, and its version for the light theme. |

## Source code

The program is C++20 and builds three executables: `cp-coach` (the window), `cp-coach-monitor`
(the background process) and `cp-coach-hosts-helper` (the root helper). To build with the tests:

```sh
sudo apt install cmake ninja-build g++ nlohmann-json3-dev libgtest-dev \
    libsqlite3-dev libssl-dev libcpp-httplib-dev \
    qt6-base-dev qt6-webengine-dev qt6-webengine-dev-tools libqt6webenginecore6-bin libgl1-mesa-dev
cmake -S . -B build -G Ninja -DCPCOACH_SANITIZE=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

`build/cp-coach` then opens the app on the repository folder.

`src/core/` has no system access: the lists of AI hosts (`domains`), the rules that decide
whether an address or a process is AI (`url`, `agents`) and the three-way merges of the sync
(`merge`).

`src/helper/` is the root helper: `helper.cpp` has the verbs, the other files one concern each
(hosts file, browser policies, nftables, the session journal).

`src/monitor/` is the background process (`cp-coach-monitor --root <app folder> [--port N]`):
`processes` reads `/proc`, `history` the browsers' SQLite files, `watcher` waits for changes to
the block, `blocker` is the session itself, `firebase` and `sync` the optional sync, `http_api`
the local server the page talks to, and `main` ties them together. `environment` holds everything
the rest reaches the system through (paths, clock, root helper), which is what the tests replace.

`src/app/` is the window: `instance` keeps one window per user and lets a second launch bring it
to the front, `monitor_client` finds or starts the monitor, `window` is the Qt WebEngine window
(close confirmation, save dialog for exports) and `browser` the fallback when no Qt window can be
shown. Without the Qt packages only the browser fallback is built.

`uninstall.sh` uses the system's `python3` for its recovery steps, so that it can undo the block
even when the helper is missing or damaged.
