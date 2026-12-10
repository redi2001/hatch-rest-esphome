/* ---------- timezones ---------- */
const US = [[3, 2, 0, 7200], [11, 1, 0, 7200]], H = 3600;
const EU = (std) => [[3, 5, 0, 3600 - std], [10, 5, 0, 7200 - std]];   // the change is at 01:00 UTC everywhere
const ZONES = [
  ["Eastern (New York)", 5 * H, 4 * H, ...US, "America/New_York America/Detroit America/Toronto"], ["Central (Chicago)", 6 * H, 5 * H, ...US, "America/Chicago"],
  ["Mountain (Denver)", 7 * H, 6 * H, ...US, "America/Denver America/Boise"], ["Arizona (no summer time)", 7 * H, 0, 0, 0, "America/Phoenix"], ["British Columbia (Vancouver)", 7 * H, 0, 0, 0, "America/Vancouver"],
  ["Pacific (Los Angeles)", 8 * H, 7 * H, ...US, "America/Los_Angeles"], ["Alaska", 9 * H, 8 * H, ...US, "America/Anchorage"], ["Hawaii", 10 * H, 0, 0, 0, "Pacific/Honolulu"],
  ["Atlantic (Halifax)", 4 * H, 3 * H, ...US, "America/Halifax"], ["Mexico City", 6 * H, 0, 0, 0, "America/Mexico_City"], ["Alberta (Edmonton)", 6 * H, 0, 0, 0, "America/Edmonton"], ["Manitoba (Winnipeg)", 5 * H, 0, 0, 0, "America/Winnipeg"], ["São Paulo, Buenos Aires", 3 * H, 0, 0, 0, "America/Sao_Paulo America/Argentina/Buenos_Aires"],
  ["UK, Ireland, Portugal", 0, -H, ...EU(0), "Europe/London Europe/Dublin Europe/Lisbon"], ["Central Europe (Paris, Berlin)", -H, -2 * H, ...EU(-H), "Europe/Paris Europe/Berlin Europe/Madrid Europe/Rome Europe/Amsterdam Europe/Stockholm Europe/Vienna Europe/Zurich Europe/Warsaw Europe/Brussels Europe/Copenhagen Europe/Oslo Europe/Prague"],
  ["Eastern Europe (Helsinki, Athens)", -2 * H, -3 * H, ...EU(-2 * H), "Europe/Helsinki Europe/Athens Europe/Kyiv Europe/Bucharest"], ["South Africa", -2 * H, 0, 0, 0, "Africa/Johannesburg"],
  ["Gulf (Dubai)", -4 * H, 0, 0, 0, "Asia/Dubai"], ["India", -5.5 * H, 0, 0, 0, "Asia/Kolkata Asia/Calcutta"], ["China, Singapore, Perth", -8 * H, 0, 0, 0, "Asia/Shanghai Asia/Singapore Australia/Perth Asia/Hong_Kong Asia/Manila"],
  ["Japan, Korea", -9 * H, 0, 0, 0, "Asia/Tokyo Asia/Seoul"], ["Sydney, Melbourne", -10 * H, -11 * H, [10, 1, 0, 7200], [4, 1, 0, 10800], "Australia/Sydney Australia/Melbourne Australia/Hobart"],
  ["Brisbane", -10 * H, 0, 0, 0, "Australia/Brisbane"], ["Adelaide", -9.5 * H, -10.5 * H, [10, 1, 0, 7200], [4, 1, 0, 10800], "Australia/Adelaide"], ["New Zealand", -12 * H, -13 * H, [9, 5, 0, 7200], [4, 1, 0, 10800], "Pacific/Auckland"],
  ["UTC", 0, 0, 0, 0, "UTC Etc/UTC"],
];
const zoneBody = (z) => (z[3] ? { label: z[0], std: z[1], dst: z[2], start: z[3], end: z[4] } : { label: z[0], std: z[1] });
// A timezone's rule as the Hatch writes it (zone_book.h, posix()): how the page finds the name of a timezone the Hatch
// has without one (Home Assistant's, the firmware's own). No name: the rule itself is shown.
const zoneRule = (z) => {
  const clock = (s) => { const a = Math.abs(s), two = (n) => String(n).padStart(2, "0"); return (s < 0 ? "-" : "") + Math.floor(a / 3600) + (a % 60 ? `:${two(Math.floor(a / 60) % 60)}:${two(a % 60)}` : a % 3600 ? `:${two(Math.floor(a / 60) % 60)}` : ""); };
  const name = (w) => { const a = Math.abs(w), two = (n) => String(n).padStart(2, "0"); return `<${w > 0 ? "-" : "+"}${two(Math.floor(a / 3600))}${Math.floor(a / 60) % 60 ? two(Math.floor(a / 60) % 60) : ""}>`; };
  const rule = (r) => `M${r[0]}.${r[1]}.${r[2]}${r[3] !== 7200 ? "/" + clock(r[3]) : ""}`;
  return name(z[1]) + clock(z[1]) + (z[3] ? `${name(z[2])}${clock(z[2])},${rule(z[3])},${rule(z[4])}` : "");
};
const zoneNamed = (rule) => ZONES.filter((x) => zoneRule(x) === rule).map((x) => x[0]).join(" / ") || rule;
// What the Hatch's timezone is called, and in a word who said it.
const zoneName = (t) => t.zone || zoneNamed(t.rule || "");
const ZONE_FROM = { page: "Chosen here", ha: "From Home Assistant", browser: "From the phone it was set up with", built: "Built in" };
const browserZone = () => { try { const tz = Intl.DateTimeFormat().resolvedOptions().timeZone; return ZONES.find((z) => z[5].split(" ").includes(tz)) || null; } catch (e) { return null; } };
