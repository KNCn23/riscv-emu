// The demo page: a terminal, a chart of who has the CPU, and a look inside.
import { REGS, codeSymbols, disassemble, hex, symbolAt } from "./disasm.js";
import { Machine } from "./machine.js";

const TEXT = {
  en: {
    title: "A computer and its operating system, from scratch",
    intro: "This page runs riscv-emu, a RISC-V computer written in C, and a small kernel that boots on it. Start tasks, crash one, and watch the kernel hand the CPU around.",
    source: "Source on GitHub", otherLang: "Türkçe",
    cpuTitle: "Who has the CPU", cpuHint: "Every column is 10 ms, one timer interrupt.",
    chart: "CPU time of each task over the last seconds", actions: "Try it", controls: "Run the machine",
    spin: "Start a busy task", crash: "Crash a task", kill: "Kill a busy task", ps: "List tasks", reset: "Restart",
    termTitle: "Terminal", keys: "Type into the terminal", termHint: "Click the terminal and type. The kernel's own shell answers; try help.",
    insideTitle: "Inside the machine", pause: "Pause", resume: "Continue", step: "One instruction", nextTrap: "Next trap",
    footer: "The emulator and the kernel are the same C code as on the command line, compiled to WebAssembly. Here the machine runs at 10 million instructions per second, so that a busy task cannot freeze your browser. Nothing you type leaves this page.",
    facts: (i) => `${(i.ms / 1000).toFixed(1)} s up, ${i.traps.toLocaleString("en")} traps`,
    free: "free",
    ready: "Nothing to do yet: the idle task has the CPU. Start a busy task, then a second one.",
    didSpin: "This task never gives up the CPU. The timer interrupt takes it away every 10 ms, so the shell still answers.",
    didSpins: (n) => `${n} busy tasks take turns, 10 ms each. None of them cooperates; the kernel makes them share.`,
    didCrash: { illegal: "The task ran a word that is not an instruction.", load: "The task read from address 0, where there is no memory.",
      store: "The task wrote to address 0, where there is no memory.", jump: "The task jumped to address 0, where there is no code.",
      stack: "The task broke its own stack pointer." },
    didCrashEnd: " The CPU trapped into the kernel, which killed the task (red mark). Everything else goes on.",
    didKill: "The kernel dropped the task and its turn goes to the others.",
    didPs: "The TICKS column is the kernel's own count of the interrupts that hit each task.",
    full: "All eight task slots are taken. Kill a task first.",
    off: "The machine is off. Restart it to go on.", lockup: "The machine locked up: its trap handler cannot run. Restart it to go on.",
    at: (task, place) => `Task ${task} is in ${place}.`, waiting: "The CPU sleeps until the next interrupt.",
    boot: "The kernel is starting.",
    trap: { timer: "Timer interrupt: the kernel is about to pick the next task.", ecall: "The task gives up the CPU by itself, with ecall.", fault: (c) => `The task did something illegal (cause ${c}).` },
    loadFailed: "The machine could not be loaded. Reload the page to try again.",
  },
  tr: {
    title: "Sıfırdan yazılmış bir bilgisayar ve işletim sistemi",
    intro: "Bu sayfa, C ile yazılmış bir RISC-V bilgisayarı olan riscv-emu'yu ve üzerinde açılan küçük bir çekirdeği çalıştırır. Görev başlat, birini çökert ve çekirdeğin işlemciyi nasıl paylaştırdığını izle.",
    source: "GitHub'da kaynak kodu", otherLang: "English",
    cpuTitle: "İşlemci kimde", cpuHint: "Her sütun 10 ms, yani bir zamanlayıcı kesmesi.",
    chart: "Son saniyelerde her görevin işlemci süresi", actions: "Dene", controls: "Makineyi çalıştır",
    spin: "Meşgul bir görev başlat", crash: "Bir görevi çökert", kill: "Meşgul bir görevi durdur", ps: "Görevleri listele", reset: "Yeniden başlat",
    termTitle: "Terminal", keys: "Terminale yaz", termHint: "Terminale tıkla ve yaz. Çekirdeğin kendi kabuğu cevap verir; help yazmayı dene.",
    insideTitle: "Makinenin içi", pause: "Duraklat", resume: "Devam et", step: "Tek komut", nextTrap: "Sonraki kesme",
    footer: "Emülatör ve çekirdek, komut satırındakiyle aynı C kodudur; burada WebAssembly'ye derlendi. Makine bu sayfada saniyede 10 milyon komut çalıştırır, böylece meşgul bir görev tarayıcını donduramaz. Yazdığın hiçbir şey bu sayfadan çıkmaz.",
    facts: (i) => `${(i.ms / 1000).toFixed(1).replace(".", ",")} sn açık, ${i.traps.toLocaleString("tr")} kesme ve istisna`,
    free: "boş",
    ready: "Henüz yapacak iş yok: işlemci boşta bekleyen görevde (idle). Meşgul bir görev başlat, sonra bir tane daha.",
    didSpin: "Bu görev işlemciyi hiç bırakmaz. Zamanlayıcı kesmesi 10 ms'de bir işlemciyi elinden alır, bu yüzden kabuk hâlâ cevap verir.",
    didSpins: (n) => `${n} meşgul görev 10 ms'lik sıralarla çalışıyor. Hiçbiri işbirliği yapmıyor; paylaşmayı çekirdek zorluyor.`,
    didCrash: { illegal: "Görev, komut olmayan bir veriyi çalıştırdı.", load: "Görev, bellek bulunmayan 0 adresini okudu.",
      store: "Görev, bellek bulunmayan 0 adresine yazdı.", jump: "Görev, kod bulunmayan 0 adresine atladı.",
      stack: "Görev kendi yığın işaretçisini bozdu." },
    didCrashEnd: " İşlemci çekirdeğe geçti, çekirdek de görevi öldürdü (kırmızı işaret). Geri kalan her şey çalışmaya devam ediyor.",
    didKill: "Çekirdek görevi listeden çıkardı, sırası diğerlerine geçti.",
    didPs: "TICKS sütunu, her göreve denk gelen kesmelerin çekirdekteki sayımıdır.",
    full: "Sekiz görev yerinin hepsi dolu. Önce bir görevi durdur.",
    off: "Makine kapandı. Devam etmek için yeniden başlat.", lockup: "Makine kilitlendi: kesme işleyicisi çalışamıyor. Devam etmek için yeniden başlat.",
    at: (task, place) => `Çalışan görev: ${task}. Bulunduğu yer: ${place}.`, waiting: "İşlemci sonraki kesmeye kadar uyuyor.",
    boot: "Çekirdek açılıyor.",
    trap: { timer: "Zamanlayıcı kesmesi: çekirdek birazdan sıradaki görevi seçecek.", ecall: "Görev, ecall ile işlemciyi kendi isteğiyle bırakıyor.", fault: (c) => `Görev geçersiz bir şey yaptı (neden ${c}).` },
    loadFailed: "Makine yüklenemedi. Yeniden denemek için sayfayı yenile.",
  },
};

const COLORS = ["#4f7089", "#6cc3ff", "#ffb52e", "#8fdc9a", "#f39ac7", "#ffd98a", "#5fd6cf", "#c9b4ff"];
const FAULT = "#ff6250";
const LANE = 30, COLUMN = 5; // pixels
const CRASHES = ["load", "illegal", "stack", "jump", "store"];

const $ = (id) => document.getElementById(id);
const calm = matchMedia("(prefers-reduced-motion: reduce)");
let lang = (() => {
  try { return localStorage.getItem("lang"); } catch { return null; }
})() ?? (navigator.language.startsWith("tr") ? "tr" : "en");
if (!TEXT[lang]) lang = "en";
const t = (key, ...args) => typeof TEXT[lang][key] === "function" ? TEXT[lang][key](...args) : TEXT[lang][key];

let machine, symbols, status = "running", paused = false;
// What the line under the chart says until a button has something to explain.
// A function, so that it follows the language.
const situation = (info) => {
  const n = info.tasks.filter((x) => x.name === "spin" && x.state !== "free").length;
  return n > 1 ? t("didSpins", n) : n ? t("didSpin") : t("ready");
};
let say = situation;
let typed = 0, crashes = 0;

/* ---- terminal ---- */

const lines = [""];
let cursor = 0;

function print(text) {
  text = text.replaceAll("\x1b[2J\x1b[H", "\f");
  for (const c of text) {
    const last = lines.length - 1;
    if (c === "\f") { lines.length = 0; lines.push(""); cursor = 0; }
    else if (c === "\n") { lines.push(""); cursor = 0; }
    else if (c === "\r") cursor = 0;
    else if (c === "\b") cursor = Math.max(0, cursor - 1);
    else { lines[last] = lines[last].slice(0, cursor) + c + lines[last].slice(cursor + 1); cursor++; }
  }
  if (lines.length > 500) lines.splice(0, lines.length - 500);

  const screen = $("screen"), line = lines.at(-1);
  const atEnd = screen.scrollHeight - screen.scrollTop - screen.clientHeight < 30;
  const mark = document.createElement("span");
  mark.className = "cursor";
  mark.textContent = line[cursor] ?? " ";
  screen.replaceChildren([...lines.slice(0, -1), line.slice(0, cursor)].join("\n"), mark, line.slice(cursor + 1));
  if (atEnd) screen.scrollTop = screen.scrollHeight;
}

function type(text) {
  for (const c of text) typed = c === "\r" ? 0 : c === "\x7f" ? Math.max(0, typed - 1) : typed + 1;
  machine.type(text);
  $("screen").scrollTop = $("screen").scrollHeight;
}

// Types a command, after deleting whatever is on the line.
function command(text) {
  if (paused) setPaused(false);
  type("\x7f".repeat(typed) + text + "\r");
}

// The text field always holds one space, so that deleting shows up as well:
// phones report no useful key codes.
const keys = $("keys");
keys.value = " ";
keys.addEventListener("input", (e) => {
  if (e.isComposing) return;
  const text = keys.value === "" ? "\x7f" : keys.value.replace(/^ /, "").replace(/\r?\n/g, "\r");
  keys.value = " ";
  if (machine && status !== "off" && status !== "lockup") {
    if (paused) setPaused(false);
    type(text);
  }
});
keys.addEventListener("compositionend", () => keys.dispatchEvent(new Event("input")));
$("screen").addEventListener("click", () => { if (getSelection().isCollapsed) keys.focus({ preventScroll: true }); });
$("screen").addEventListener("keydown", (e) => {
  if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !e.altKey) keys.focus({ preventScroll: true });
});

/* ---- who has the CPU ---- */

const laneNames = [];

function drawLanes(info) {
  let shown = 5;
  info.tasks.forEach((task, i) => { if (task.state !== "free") shown = Math.max(shown, i + 1); });
  const canvas = $("chart"), scale = devicePixelRatio || 1;
  const width = canvas.clientWidth, height = shown * LANE;
  if (canvas.width !== Math.round(width * scale) || canvas.height !== Math.round(height * scale)) {
    canvas.style.height = `${height}px`;
    canvas.width = Math.round(width * scale);
    canvas.height = Math.round(height * scale);
  }

  const history = machine.history(info, Math.ceil(width / COLUMN) + 1);
  const g = canvas.getContext("2d");
  g.setTransform(scale, 0, 0, scale, 0, 0);
  g.clearRect(0, 0, width, height);
  g.fillStyle = "#29485f";
  for (let i = 0; i < shown; i++) g.fillRect(0, i * LANE, width, 1);
  history.forEach((c, n) => {
    if (!c) return;
    const x = width - (history.length - n) * COLUMN;
    for (let i = 0; i < shown; i++) {
      if (c.share[i]) {
        // A task that had the CPU only briefly still gets a visible line.
        const h = Math.max(2, (c.share[i] / info.columnTicks) * (LANE - 8));
        g.fillStyle = COLORS[i];
        g.fillRect(x, (i + 1) * LANE - 3 - h, COLUMN - 1, h);
      }
      if (c.faults >> i & 1) {
        g.fillStyle = FAULT;
        g.fillRect(x - 1, i * LANE + 4, COLUMN + 1, LANE - 7);
      }
    }
  });

  const second = history.slice(-101, -1).filter(Boolean);
  const items = info.tasks.slice(0, shown).map((task, i) => {
    const free = task.state === "free";
    const used = second.reduce((sum, c) => sum + c.share[i], 0) / (info.columnTicks * (second.length || 1));
    const percent = free ? "" : used > 0 && used < 0.01 ? "<1%" : `${Math.round(used * 100)}%`;
    return [free, `${i} ${free ? t("free") : task.name}`, percent];
  });
  const key = JSON.stringify(items);
  if (laneNames.key === key) return;
  laneNames.key = key;
  $("lanes").replaceChildren(...items.map(([free, name, percent], i) => {
    const li = document.createElement("li"), out = document.createElement("output");
    li.style.setProperty("--color", COLORS[i]);
    li.classList.toggle("free", free);
    out.textContent = percent;
    li.append(name, out);
    return li;
  }));
}

/* ---- inside the machine ---- */

const place = (address) => {
  const s = symbolAt(symbols, address);
  return s && s.offset < 4096 ? s.name + (s.offset ? `+${s.offset}` : "") : `0x${hex(address)}`;
};

let oldRegs = null;

function drawInside(info, stepped) {
  const task = info.tasks[info.current];
  const s = symbolAt(symbols, info.pc);
  let where = !task ? t("boot") : t("at", `${task.id} (${task.name})`, place(info.pc));
  if (info.status === "waiting") where += ` ${t("waiting")}`;
  if (stepped === "trap" && s?.name === "trap_entry") {
    const words = TEXT[lang].trap;
    where = info.mcause >>> 31 ? words.timer : info.mcause === 11 ? words.ecall : words.fault(info.mcause);
  }
  if (info.status === "off") where = t("off");
  if (info.status === "lockup") where = t("lockup");
  $("where").textContent = where;

  const rows = [];
  for (let a = info.pc - 12; a <= info.pc + 20; a += 4) {
    const li = document.createElement("li"), addr = document.createElement("span");
    const word = machine.word(a, info.ram);
    addr.textContent = hex(a);
    li.append(addr, word === null ? "-" : disassemble(word, a, place));
    if (a === info.pc) { li.className = "now"; li.setAttribute("aria-current", "true"); }
    rows.push(li);
  }
  $("code").replaceChildren(...rows);

  const values = [["pc", info.pc], ...REGS.slice(1).map((name, i) => [name, info.x[i + 1]]),
    ["mstatus", info.mstatus], ["mepc", info.mepc], ["mcause", info.mcause], ["mtval", info.mtval]];
  $("regs").replaceChildren(...values.map(([name, value], i) => {
    const div = document.createElement("div"), dt = document.createElement("dt"), dd = document.createElement("dd");
    dt.textContent = name;
    dd.textContent = hex(value);
    if (stepped && oldRegs && oldRegs[i] !== value) div.className = "changed";
    div.append(dt, dd);
    return div;
  }));
  oldRegs = values.map(([, value]) => value);
}

/* ---- running ---- */

const stopped = () => status === "off" || status === "lockup";

function draw(stepped) {
  const text = machine.output();
  if (text) print(text);
  const info = machine.info();
  drawLanes(info);
  if (stepped !== undefined) drawInside(info, stepped);
  $("facts").textContent = t("facts", info);
  const what = stopped() ? t(status) : say(info);
  if ($("what").textContent !== what) $("what").textContent = what;
  document.querySelector('[data-run="kill"]').disabled = stopped() || !info.tasks.some((x) => x.name === "spin" && x.state !== "free");
  for (const run of ["spin", "crash", "ps"]) document.querySelector(`[data-run="${run}"]`).disabled = stopped();
  for (const id of ["pause", "step", "trap"]) $(id).disabled = stopped();
}

let last = 0, lastInside = 0, lastDraw = 0;

function frame(time) {
  requestAnimationFrame(frame);
  const ms = Math.min(time - last, 50); // a hidden tab does not catch up
  last = time;
  if (paused || stopped() || ms <= 0) return;
  status = machine.advance(ms);
  if (calm.matches && time - lastDraw < 500 && !stopped()) return;
  lastDraw = time;
  const inside = time - lastInside > 250 || stopped();
  if (inside) lastInside = time;
  draw(inside ? false : undefined);
}

function setPaused(on) {
  paused = on;
  $("pause").textContent = t(paused ? "resume" : "pause");
  if (machine) draw(false);
}

$("pause").addEventListener("click", () => setPaused(!paused));
$("step").addEventListener("click", () => { setPaused(true); status = machine.step(); draw("step"); });
$("trap").addEventListener("click", () => { setPaused(true); status = machine.nextTrap(); draw("trap"); });

const actions = {
  spin() {
    const tasks = machine.info().tasks;
    if (tasks.every((x) => x.state !== "free")) { say = () => t("full"); return; }
    command("spin");
    say = situation;
  },
  crash() {
    if (machine.info().tasks.every((x) => x.state !== "free")) { say = () => t("full"); return; }
    const kind = CRASHES[crashes++ % CRASHES.length];
    command(`crash ${kind}`);
    say = () => TEXT[lang].didCrash[kind] + t("didCrashEnd");
  },
  kill() {
    const task = machine.info().tasks.findLast((x) => x.name === "spin" && x.state !== "free");
    if (task) command(`kill ${task.id}`);
    say = () => t("didKill");
  },
  ps() { command("ps"); say = () => t("didPs"); },
  reset() {
    machine.boot();
    status = "running";
    typed = 0;
    print("\f");
    say = situation;
    setPaused(false);
  },
};
for (const button of document.querySelectorAll("[data-run]"))
  button.addEventListener("click", () => { if (machine) actions[button.dataset.run](); });

/* ---- language and start ---- */

function translate() {
  document.documentElement.lang = lang;
  for (const el of document.querySelectorAll("[data-t]")) el.textContent = t(el.dataset.t);
  for (const el of document.querySelectorAll("[data-t-label]")) el.setAttribute("aria-label", t(el.dataset.tLabel));
  $("lang").textContent = t("otherLang");
  $("lang").lang = lang === "en" ? "tr" : "en";
  setPaused(paused);
}
$("lang").addEventListener("click", () => {
  lang = lang === "en" ? "tr" : "en";
  try { localStorage.setItem("lang", lang); } catch { /* private mode */ }
  translate();
});

translate();
try {
  const read = async (name) => {
    const response = await fetch(name);
    if (!response.ok) throw new Error(`${name}: ${response.status}`);
    return new Uint8Array(await response.arrayBuffer());
  };
  const [wasm, elf] = await Promise.all([read("riscv-emu.wasm"), read("mini-riscv-os.elf")]);
  symbols = codeSymbols(elf);
  machine = await Machine.load(wasm, elf);
  requestAnimationFrame((time) => { last = time; frame(time); });
} catch (error) {
  console.error(error);
  $("what").textContent = t("loadFailed");
}
