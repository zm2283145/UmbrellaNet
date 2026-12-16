// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace umbrellanet {

// Shared CSS for PS2 Outbreak CRT Status Monitor, animated scanner bars, and 4-slot Survivor Cards.
inline constexpr std::string_view kSurvivorCardCss = R"CSS(
@keyframes crtScannerSweep {
  0%   { transform: translateX(-120%); }
  100% { transform: translateX(260%); }
}
@keyframes livePulse {
  0%, 100% { box-shadow: 0 0 0 0 rgba(74, 222, 128, 0.75), 0 0 8px #22c55e; opacity: 1; }
  50%      { box-shadow: 0 0 0 6px rgba(74, 222, 128, 0), 0 0 12px #4ade80; opacity: 0.78; }
}
@keyframes dangerPulse {
  0%, 100% { box-shadow: inset 0 0 6px rgba(239, 68, 68, 0.25), 0 0 0 1px rgba(239, 68, 68, 0.35); }
  50%      { box-shadow: inset 0 0 14px rgba(239, 68, 68, 0.65), 0 0 8px rgba(239, 68, 68, 0.5); }
}
@keyframes ecgSweep {
  0%   { stroke-dashoffset: 120; }
  100% { stroke-dashoffset: 0; }
}
@keyframes roomAmberGlow {
  0%   { box-shadow: inset 0 0 0 1px rgba(251, 191, 36, 0.55), 0 0 22px rgba(217, 124, 36, 0.45); border-color: #f59e0b; }
  100% { box-shadow: inset 0 0 0 1px rgba(217, 124, 36, 0.28), 0 4px 16px rgba(122, 72, 21, 0.25); border-color: #d97c24; }
}
.crt-scan-hdr {
  position: relative;
  overflow: hidden;
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 6px 11px;
  background:
    repeating-linear-gradient(0deg, rgba(16, 185, 129, 0.09) 0 1px, rgba(5, 12, 42, 0.92) 1px 3px),
    linear-gradient(90deg, #081827 0%, #0a2824 50%, #081827 100%);
  border: 1px solid #1f5f5b;
  box-shadow: inset 0 0 0 1px rgba(74, 222, 128, 0.16);
  border-radius: 4px;
  font-size: 0.75rem;
  font-weight: 800;
  letter-spacing: 0.09em;
  text-transform: uppercase;
  color: #bbf7d0;
  margin-bottom: 9px;
}
.crt-scan-hdr::after {
  content: "";
  position: absolute;
  top: 0;
  bottom: 0;
  left: 0;
  width: 42%;
  background: linear-gradient(90deg, transparent 0%, rgba(74, 222, 128, 0.18) 35%, rgba(134, 239, 172, 0.52) 50%, rgba(74, 222, 128, 0.18) 65%, transparent 100%);
  animation: crtScannerSweep 3.4s linear infinite;
  pointer-events: none;
}
.crt-scan-hdr .cnt-pill {
  position: relative;
  z-index: 1;
  padding: 1px 7px;
  border-radius: 3px;
  background: rgba(5, 18, 24, 0.85);
  border: 1px solid rgba(74, 222, 128, 0.45);
  color: #86efac;
  font-size: 0.72rem;
}
.crt-scan-hdr > span:first-child { position: relative; z-index: 1; }
.rooms-grid { display: flex; flex-direction: column; gap: 12px; }
.room-box {
  background: linear-gradient(180deg, rgba(11, 20, 68, 0.92) 0%, rgba(6, 11, 42, 0.96) 100%);
  border: 1px solid #2d4296;
  box-shadow: inset 0 0 0 1px rgba(85, 111, 209, 0.28), 0 4px 16px rgba(2, 5, 22, 0.65);
  border-radius: 6px;
  padding: 11px 12px;
  transition: border-color 0.4s ease, box-shadow 0.4s ease, background 0.4s ease;
}
.room-box.changed {
  background:
    radial-gradient(circle at 18% 0%, rgba(217, 124, 36, 0.30) 0%, rgba(122, 72, 21, 0.22) 42%, rgba(8, 13, 46, 0.96) 100%);
  border-color: #d97c24;
  animation: roomAmberGlow 2.4s ease-out forwards;
}
.rm-meta-line2 {
  margin-top: 2px;
  font-size: 0.73rem;
  color: #7e96d6;
}
.room-top {
  display: flex;
  flex-wrap: wrap;
  align-items: flex-start;
  justify-content: space-between;
  gap: 10px;
  padding-bottom: 9px;
  border-bottom: 1px solid rgba(67, 97, 201, 0.42);
}
.rm-title-line {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 7px;
  font-size: 0.94rem;
  font-weight: 800;
  color: #f1f5f9;
}
.rm-sub-line {
  margin-top: 2px;
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 6px;
  font-size: 0.78rem;
  color: #9fb3e8;
}
.diff-easy { color: #4ade80; font-weight: 700; }
.diff-norm { color: #bae6fd; font-weight: 700; }
.diff-hard { color: #fbbf24; font-weight: 700; }
.diff-vhard { color: #f87171; font-weight: 700; }
.rm-right {
  text-align: right;
  display: flex;
  flex-direction: column;
  align-items: flex-end;
  gap: 2px;
}
.rm-state-row {
  display: flex;
  align-items: center;
  gap: 7px;
}
.rm-state-open {
  padding: 1px 7px;
  border-radius: 3px;
  font-size: 0.7rem;
  font-weight: 800;
  letter-spacing: 0.06em;
  background: rgba(56, 189, 248, 0.16);
  border: 1px solid rgba(56, 189, 248, 0.5);
  color: #7dd3fc;
}
.rm-state-playing {
  padding: 1px 7px;
  border-radius: 3px;
  font-size: 0.7rem;
  font-weight: 800;
  letter-spacing: 0.06em;
  background: rgba(34, 197, 94, 0.18);
  border: 1px solid rgba(74, 222, 128, 0.55);
  color: #86efac;
}
.rm-clock {
  font-family: ui-monospace, SFMono-Regular, Consolas, monospace;
  font-size: 0.84rem;
  font-weight: 700;
  color: #e2e8f0;
}
.rm-conn-sub {
  font-size: 0.72rem;
  color: #fbbf24;
}
.survivors-grid {
  margin-top: 10px;
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(248px, 1fr));
  gap: 9px;
}
.surv-card {
  background: linear-gradient(180deg, rgba(10, 17, 54, 0.95) 0%, rgba(6, 10, 34, 0.98) 100%);
  border: 1px solid #2b3f8c;
  box-shadow: inset 0 0 0 1px rgba(85, 111, 209, 0.2);
  border-radius: 6px;
  padding: 9px 10px;
  display: flex;
  flex-direction: column;
  gap: 7px;
}
.surv-card.departed {
  opacity: 0.62;
  background: rgba(8, 12, 38, 0.68);
  border-color: #1f2e66;
}
.surv-card.empty-slot {
  min-height: 96px;
  background: rgba(6, 10, 36, 0.42);
  border: 1px dashed #273a80;
  box-shadow: none;
  align-items: center;
  justify-content: center;
  flex-direction: row;
  gap: 8px;
  color: #5168ab;
  font-size: 0.76rem;
  font-weight: 600;
}
.surv-card.empty-slot svg { width: 26px; height: 26px; opacity: 0.55; }
.sc-top { display: flex; align-items: center; gap: 9px; }
.sc-portrait {
  width: 44px;
  height: 44px;
  flex: 0 0 44px;
  border-radius: 6px;
  background: radial-gradient(circle at 50% 35%, rgba(85, 111, 209, 0.25), rgba(7, 11, 38, 0.78));
  border: 1px solid #354da8;
  display: flex;
  align-items: center;
  justify-content: center;
  overflow: hidden;
}
.sc-portrait svg { width: 40px; height: 40px; display: block; }
.sc-ident { flex: 1 1 auto; min-width: 0; }
.sc-name-row { display: flex; align-items: center; gap: 5px; flex-wrap: wrap; }
.sc-nick {
  font-weight: 800;
  font-size: 0.86rem;
  color: #f8fafc;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.host-star { color: #facc15; font-size: 0.88rem; line-height: 1; text-shadow: 0 0 6px rgba(250, 204, 21, 0.55); }
.sc-char {
  color: #cbd5e1;
  font-size: 0.73rem;
  font-weight: 700;
  letter-spacing: 0.02em;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.sc-loc {
  color: #7dd3fc;
  font-size: 0.74rem;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
  margin-top: 1px;
}
.sc-vitals { display: flex; align-items: center; gap: 6px; }
.sc-hp-bar {
  position: relative;
  flex: 1 1 auto;
  height: 19px;
  background: #0b1230;
  border: 1px solid #2e4392;
  border-radius: 4px;
  overflow: hidden;
}
.sc-hp-bar.pulse { animation: dangerPulse 1.35s ease-in-out infinite; }
.sc-hp-fill { height: 100%; transition: width 0.25s ease; }
.sc-hp-text {
  position: absolute;
  inset: 0;
  display: flex;
  align-items: center;
  justify-content: center;
  font-size: 0.73rem;
  font-weight: 800;
  letter-spacing: 0.03em;
  color: #f8fafc;
  text-shadow: 0 1px 3px rgba(0, 0, 0, 0.95);
  pointer-events: none;
}
.sc-virus-pill {
  flex: 0 0 auto;
  display: inline-flex;
  align-items: center;
  gap: 3px;
  height: 19px;
  padding: 0 6px;
  border-radius: 4px;
  font-size: 0.7rem;
  font-weight: 800;
  letter-spacing: 0.02em;
  border: 1px solid transparent;
}
.v-s0 { background: rgba(14, 165, 233, 0.16); color: #7dd3fc; border-color: rgba(56, 189, 248, 0.42); }
.v-s1 { background: rgba(245, 158, 11, 0.18); color: #fcd34d; border-color: rgba(245, 158, 11, 0.45); }
.v-s2 { background: rgba(249, 115, 22, 0.2); color: #fdba74; border-color: rgba(249, 115, 22, 0.5); }
.v-s3 { background: rgba(239, 68, 68, 0.24); color: #fca5a5; border-color: rgba(239, 68, 68, 0.55); }
.v-zom { background: rgba(168, 85, 247, 0.26); color: #f3e8ff; border-color: rgba(168, 85, 247, 0.62); }
.sc-ailments { display: flex; flex-wrap: wrap; gap: 4px; }
.sc-depart-note {
  padding: 4px 8px;
  border-radius: 4px;
  background: rgba(15, 23, 62, 0.75);
  border: 1px solid rgba(100, 116, 139, 0.35);
  color: #cbd5e1;
  font-size: 0.74rem;
  font-weight: 700;
}
.sc-depart-note.died {
  background: rgba(127, 29, 29, 0.32);
  border-color: rgba(239, 68, 68, 0.45);
  color: #fca5a5;
}
.sc-inv-row { display: flex; align-items: center; gap: 5px; }
.sc-slots4 { display: grid; grid-template-columns: repeat(4, 38px); gap: 4px; }
.sc-slot {
  position: relative;
  width: 38px;
  height: 38px;
  border-radius: 5px;
  background: #091032;
  border: 1px solid #293e8a;
  display: flex;
  align-items: center;
  justify-content: center;
}
.sc-slot.empty {
  background: rgba(7, 12, 40, 0.45);
  border-style: dashed;
  border-color: #1f306e;
}
.sc-slot.eq {
  border-color: #38bdf8;
  box-shadow: 0 0 0 1px rgba(56, 189, 248, 0.4), inset 0 0 9px rgba(56, 189, 248, 0.18);
}
.sc-slot.personal {
  background: radial-gradient(circle at 50% 30%, rgba(245, 158, 11, 0.16), #0a1236 75%);
  border-color: rgba(245, 158, 11, 0.5);
}
.sc-slot svg { width: 25px; height: 25px; display: block; }
.sc-cnt {
  position: absolute;
  right: 2px;
  bottom: 1px;
  padding: 0 3px;
  border-radius: 3px;
  background: rgba(4, 7, 26, 0.92);
  border: 1px solid rgba(148, 163, 184, 0.35);
  font-size: 0.62rem;
  font-weight: 800;
  line-height: 1.2;
  color: #f1f5f9;
}
.sc-sep { width: 1px; height: 26px; background: #293e8a; margin: 0 1px; }
.sc-pack-row {
  display: flex;
  align-items: center;
  gap: 5px;
  padding-top: 4px;
  border-top: 1px dashed rgba(67, 97, 201, 0.38);
}
.sc-pack-tag {
  font-size: 0.63rem;
  font-weight: 800;
  letter-spacing: 0.05em;
  color: #93c5fd;
  width: 34px;
  text-transform: uppercase;
}
@media (max-width: 600px) {
  .survivors-grid { grid-template-columns: 1fr; }
  .sc-slots4 { grid-template-columns: repeat(4, 35px); }
  .sc-slot { width: 35px; height: 35px; }
}
)CSS";

// Clean-room custom inline SVG vector icon set (8 survivor portraits + NPC + 8 personal gear + item categories).
inline constexpr std::string_view kSurvivorCardJsPart1 = R"JS(
function portraitSvg(charId, npcModel) {
  if (npcModel && npcModel > 0) {
    return `<svg viewBox="0 0 48 48" fill="none"><circle cx="24" cy="16" r="8" fill="#94a3b8"/><path d="M10 42c1-9 7-14 14-14s13 5 14 14" fill="#475569"/><path d="M17 14h14v4H17z" fill="#1e293b"/></svg>`;
  }
  switch (charId) {
    case 0: // Kevin Ryman — R.P.D. blue uniform + badge + swept hair
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M9 44c1.5-10 7-15 15-15s13.5 5 15 15" fill="#1d4ed8"/><path d="M19 29l5 6 5-6" fill="#0f172a"/><circle cx="24" cy="17" r="8.5" fill="#f1c27d"/><path d="M15 16c1-6 6-9 11-8 3 .5 6 2 7 6-4-2-8-2-12-1-2 .5-4 1.5-6 3z" fill="#3b2314"/><polygon points="31,35 32.5,38 35,38.5 33,40.5 33.5,43 31,41.5 28.5,43 29,40.5 27,38.5 29.5,38" fill="#facc15"/></svg>`;
    case 1: // Mark Wilkins — broad security guard navy shirt + glasses
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M7 44c2-11 8-16 17-16s15 5 17 16" fill="#1e3a5f"/><path d="M20 28h8l-4 8z" fill="#e2e8f0"/><circle cx="24" cy="17" r="9" fill="#8d5524"/><path d="M16 12c2-3 14-3 16 0v3H16z" fill="#1f2937"/><rect x="17" y="15" width="6" height="3.5" rx="1" stroke="#e2e8f0" stroke-width="1.4"/><rect x="25" y="15" width="6" height="3.5" rx="1" stroke="#e2e8f0" stroke-width="1.4"/></svg>`;
    case 2: // Jim Chapman — subway cap + orange/amber vest
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M9 44c1.5-10 7-15 15-15s13.5 5 15 15" fill="#ea580c"/><path d="M17 29h14v15H17z" fill="#fed7aa" fill-opacity=".22"/><circle cx="24" cy="18" r="8.2" fill="#8d5524"/><path d="M15 14c1-5 6-7 10-7 5 0 8 2 9 7H15z" fill="#2563eb"/><path d="M14 14h22v2.5H14z" fill="#1e40af"/></svg>`;
    case 3: // George Hamilton — white doctor coat + stethoscope
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M9 44c1.5-10 7-15 15-15s13.5 5 15 15" fill="#e2e8f0"/><path d="M20 29l4 9 4-9" fill="#0284c7"/><path d="M17 30c0 6 3 9 7 9s7-3 7-9" stroke="#334155" stroke-width="2"/><circle cx="31" cy="38" r="2.2" fill="#64748b"/><circle cx="24" cy="17" r="8.3" fill="#f1c27d"/><path d="M16 15c1-5 5-8 10-7 4 .4 6 3 6 7-4-2-11-2-16 0z" fill="#78350f"/></svg>`;
    case 4: // David King — dark leather vest + utility strap
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M8 44c1.8-10 7.5-15 16-15s14.2 5 16 15" fill="#451a03"/><path d="M15 30l14 14" stroke="#a16207" stroke-width="3"/><circle cx="24" cy="17" r="8.4" fill="#e0ac69"/><path d="M15 16c0-6 5-9 10-9s9 3 9 9c-3-2-6-3-9-3s-7 1-10 3z" fill="#27272a"/></svg>`;
    case 5: // Alyssa Ashcroft — crimson reporter suit + blonde bob
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M10 44c1.5-9.5 6.5-14.5 14-14.5S36.5 34.5 38 44" fill="#be123c"/><path d="M20 29.5l4 6 4-6" fill="#fde68a"/><path d="M14 17c0-6.5 4.5-10 10-10s10 3.5 10 10v7H14z" fill="#facc15"/><circle cx="24" cy="18" r="7.6" fill="#f8d5b0"/></svg>`;
    case 6: // Yoko Suzuki — student cardigan + glasses + knapsack straps
      return `<svg viewBox="0 0 48 48" fill="none"><path d="M10 44c1.5-9.5 6.5-14.5 14-14.5S36.5 34.5 38 44" fill="#334155"/><path d="M15 31v13M33 31v13" stroke="#dc2626" stroke-width="3"/><path d="M14 17c0-6.5 4.5-10 10-10s10 3.5 10 10v6H14z" fill="#0f172a"/><circle cx="24" cy="18" r="7.5" fill="#f8d5b0"/><rect x="17.5" y="16.5" width="5.5" height="3.2" rx="1" stroke="#1e293b" stroke-width="1.3"/><rect x="25" y="16.5" width="5.5" height="3.2" rx="1" stroke="#1e293b" stroke-width="1.3"/></svg>`;
    case 7: // Cindy Lennox — waitress vest + bow tie + ponytail
      return `<svg viewBox="0 0 48 48" fill="none"><circle cx="33" cy="14" r="4.5" fill="#92400e"/><path d="M10 44c1.5-9.5 6.5-14.5 14-14.5S36.5 34.5 38 44" fill="#0f766e"/><polygon points="21,31 24,33 21,35" fill="#f43f5e"/><polygon points="27,31 24,33 27,35" fill="#f43f5e"/><circle cx="24" cy="18" r="7.8" fill="#f8d5b0"/><path d="M16 16c1-5 5-8 9-8 4 0 7 3 8 8-4-2-12-2-17 0z" fill="#92400e"/></svg>`;
    default:
      return `<svg viewBox="0 0 48 48" fill="none"><circle cx="24" cy="17" r="8" fill="#64748b"/><path d="M10 43c1.5-9 6.5-14 14-14s12.5 5 14 14" fill="#334155"/></svg>`;
  }
}
)JS";

inline constexpr std::string_view kSurvivorCardJsPart2 = R"JS(
function itemVectorSvg(cat) {
  switch (cat) {
    case 'kevin45':
    case 'personal_kevin':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M4 11h19l2 3h-6l-2 9h-5l1.5-8H4z" fill="#cbd5e1" stroke="#38bdf8" stroke-width="1.4"/><rect x="6" y="12.5" width="11" height="2" fill="#0ea5e9"/></svg>`;
    case 'handgun':
    case 'personal_mark':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M5 11h17l1.5 3.5H17l-1.8 8.5h-4.7l1.3-7.5H5z" fill="#94a3b8" stroke="#e2e8f0" stroke-width="1.3"/></svg>`;
    case 'magnum':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M3 11h22v3.5H16l-2 9H9.5l1.5-8H3z" fill="#e2e8f0" stroke="#facc15" stroke-width="1.3"/><circle cx="13" cy="13.5" r="2.2" fill="#475569"/></svg>`;
    case 'shotgun':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M2 14h27v2.6H12l-5 5.4H3l3-4.5H2z" fill="#cbd5e1"/><rect x="13" y="16.5" width="9" height="2.4" rx="1" fill="#b45309"/></svg>`;
    case 'smg':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M5 12h19v3.5h-5v7h-3v-7h-4l-1.5 6.5H7l1-6.5H5z" fill="#94a3b8" stroke="#cbd5e1" stroke-width="1.1"/></svg>`;
    case 'rifle':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M2 14h28v2.5H15v5.5h-2.8v-5.5H8l-4 4.5H2z" fill="#94a3b8"/><rect x="11" y="11" width="8" height="2.2" rx="1" fill="#38bdf8"/></svg>`;
    case 'launcher':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="4" y="11" width="19" height="6" rx="2" fill="#64748b" stroke="#f97316" stroke-width="1.3"/><path d="M11 17l-2 7h4l1.5-7M23 12h5v4h-5z" fill="#94a3b8"/></svg>`;
    case 'spray_weapon':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="10" y="10" width="10" height="16" rx="2" fill="#eab308"/><path d="M13 7h4v3h-4zM20 9h4" stroke="#fef08a" stroke-width="1.8"/></svg>`;
    case 'melee_blade':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M6 25l6-6m0 0L25 6c1 3 0 6-3 9l-7 7-3-3z" stroke="#e2e8f0" stroke-width="2" fill="#cbd5e1"/><path d="M5 26l5-5" stroke="#b45309" stroke-width="3.2" stroke-linecap="round"/></svg>`;
    case 'melee_blunt':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M6 26L26 6" stroke="#94a3b8" stroke-width="4" stroke-linecap="round"/><path d="M6 26l4-4" stroke="#475569" stroke-width="4.5" stroke-linecap="round"/></svg>`;
    case 'thrown':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="11" y="12" width="10" height="14" rx="3" fill="#ea580c"/><path d="M16 6c2 2 2 4 0 6-2-2-2-4 0-6z" fill="#facc15"/></svg>`;
    case 'magazine':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M11 7h9l-2 18h-9z" fill="#475569" stroke="#cbd5e1" stroke-width="1.4"/><line x1="12" y1="11" x2="18" y2="11" stroke="#facc15" stroke-width="1.6"/></svg>`;
    case 'ammo':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="5" y="14" width="22" height="12" rx="2" fill="#1e3a8a" stroke="#60a5fa" stroke-width="1.3"/><path d="M9 14V9c0-1.5 2-1.5 2 0v5M15 14V9c0-1.5 2-1.5 2 0v5M21 14V9c0-1.5 2-1.5 2 0v5" stroke="#facc15" stroke-width="1.8"/></svg>`;
    case 'herb_green':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M16 26V12M16 18c-5-1-8-5-7-9 4 0 7 3 7 9zm0-2c5-1 8-5 7-9-4 0-7 3-7 9zm0-5c-2-3-2-6 0-8 2 2 2 5 0 8z" stroke="#22c55e" stroke-width="1.8" fill="#16a34a" fill-opacity=".45"/></svg>`;
    case 'herb_blue':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M16 26V12M16 18c-5-1-8-5-7-9 4 0 7 3 7 9zm0-2c5-1 8-5 7-9-4 0-7 3-7 9zm0-5c-2-3-2-6 0-8 2 2 2 5 0 8z" stroke="#38bdf8" stroke-width="1.8" fill="#0284c7" fill-opacity=".45"/></svg>`;
    case 'herb_red':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M16 26V12M16 18c-5-1-8-5-7-9 4 0 7 3 7 9zm0-2c5-1 8-5 7-9-4 0-7 3-7 9zm0-5c-2-3-2-6 0-8 2 2 2 5 0 8z" stroke="#f43f5e" stroke-width="1.8" fill="#e11d48" fill-opacity=".45"/></svg>`;
    case 'herb_mixed':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M8 15h16l-2 9H10z" fill="#15803d" stroke="#86efac" stroke-width="1.4"/><path d="M11 15c2-4 8-4 10 0" fill="#fde047"/></svg>`;
    case 'aid_spray':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="10" y="9" width="12" height="18" rx="2.5" fill="#f8fafc" stroke="#22c55e" stroke-width="1.5"/><rect x="13" y="5" width="6" height="4" rx="1" fill="#22c55e"/><path d="M16 14v8M12 18h8" stroke="#16a34a" stroke-width="2.4"/></svg>`;
    case 'medicine':
    case 'personal_george':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="6" y="9" width="20" height="15" rx="3" fill="#f8fafc" stroke="#ef4444" stroke-width="1.5"/><path d="M12 9V7h8v2M16 13v7M12.5 16.5h7" stroke="#dc2626" stroke-width="2.2"/></svg>`;
    case 'antivirus':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="11" y="7" width="10" height="18" rx="4" fill="#0ea5e9" fill-opacity=".35" stroke="#38bdf8" stroke-width="1.5"/><rect x="12.5" y="15" width="7" height="8.5" rx="2.5" fill="#38bdf8"/></svg>`;
    case 'bottle':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M13 6h6v5l4 6v8a2 2 0 0 1-2 2H11a2 2 0 0 1-2-2v-8l4-6z" fill="#a855f7" fill-opacity=".3" stroke="#d8b4fe" stroke-width="1.5"/></svg>`;
    case 'key':
      return `<svg viewBox="0 0 32 32" fill="none"><circle cx="11" cy="16" r="5" stroke="#facc15" stroke-width="2.2"/><path d="M16 16h11v4M23 16v3" stroke="#facc15" stroke-width="2.2" stroke-linecap="round"/></svg>`;
    case 'personal_jim':
      return `<svg viewBox="0 0 32 32" fill="none"><circle cx="16" cy="16" r="10" fill="#eab308" stroke="#fef08a" stroke-width="1.6"/><polygon points="16,10 17.8,14 22,14.4 18.8,17.2 19.7,21.4 16,19.2 12.3,21.4 13.2,17.2 10,14.4 14.2,14" fill="#713f12"/></svg>`;
    case 'personal_david':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="6" y="12" width="20" height="13" rx="2.5" fill="#78350f" stroke="#f59e0b" stroke-width="1.4"/><path d="M11 12V8l3-2v6M20 12V7h3v5" stroke="#cbd5e1" stroke-width="1.8"/><rect x="13" y="16" width="6" height="3" rx="1" fill="#f59e0b"/></svg>`;
    case 'personal_alyssa':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M8 25V9l3-2M14 25V8h3M20 25V9l3 2M6 25h20" stroke="#e2e8f0" stroke-width="1.9" stroke-linecap="round"/></svg>`;
    case 'personal_yoko':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="8" y="9" width="16" height="17" rx="4" fill="#b91c1c" stroke="#fca5a5" stroke-width="1.4"/><path d="M12 9V6h8v3" stroke="#fca5a5" stroke-width="1.6"/><rect x="11" y="16" width="10" height="6" rx="1.5" fill="#7f1d1d"/></svg>`;
    case 'personal_cindy':
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="5" y="9" width="22" height="15" rx="2.5" fill="#14532d" stroke="#86efac" stroke-width="1.4"/><line x1="16" y1="9" x2="16" y2="24" stroke="#86efac"/><line x1="5" y1="16.5" x2="27" y2="16.5" stroke="#86efac"/><circle cx="10.5" cy="13" r="2" fill="#22c55e"/><circle cx="21.5" cy="13" r="2" fill="#38bdf8"/><circle cx="10.5" cy="20" r="2" fill="#f43f5e"/><circle cx="21.5" cy="20" r="2" fill="#fde047"/></svg>`;
    case 'tool':
    case 'personal_npc':
      return `<svg viewBox="0 0 32 32" fill="none"><path d="M10 22L22 10m-2-3l5 5-3 3-5-5z" stroke="#94a3b8" stroke-width="2" stroke-linecap="round"/></svg>`;
    case 'empty':
      return '';
    default:
      return `<svg viewBox="0 0 32 32" fill="none"><rect x="7" y="7" width="18" height="18" rx="3" stroke="#64748b" stroke-width="1.5"/><path d="M13.5 13a2.5 2.5 0 1 1 3.5 2.3c-.9.4-1 1-1 2.2m0 3h.02" stroke="#94a3b8" stroke-width="1.8" stroke-linecap="round"/></svg>`;
  }
}
)JS";

inline constexpr std::string_view kSurvivorCardJsPart3 = R"JS(
function esc(s) {
  return String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}
function diffName(d) {
  return ['Easy', 'Normal', 'Hard', 'Very hard'][d] || ('Diff ' + d);
}
function diffClass(d) {
  return ['diff-easy', 'diff-norm', 'diff-hard', 'diff-vhard'][d] || 'diff-norm';
}
function formatDuration(sec) {
  const s = Math.max(0, Math.floor(Number(sec) || 0));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const r = s % 60;
  const mm = String(m).padStart(h > 0 ? 2 : 1, '0');
  const ss = String(r).padStart(2, '0');
  return h > 0 ? `${h}:${mm}:${ss}` : `${mm}:${ss}`;
}
function hpBarColor(cond) {
  if (cond === 'Fine') return '#16a34a';
  if (cond === 'Caution') return '#d97706';
  if (cond === 'Zombie') return '#7e22ce';
  if (cond === 'Dead') return '#475569';
  return '#dc2626';
}
function virusPillHtml(t) {
  if (!t.active) {
    return `<span class="sc-virus-pill v-s0" title="T-Virus Gauge: 0% (Lobby Standby)">0%</span>`;
  }
  if (t.zombified) {
    return `<span class="sc-virus-pill v-zom" title="T-Virus: 100% (Zombified)">ZOMBIE</span>`;
  }
  const stg = t.virus_stage ?? 0;
  const cls = ['v-s0', 'v-s1', 'v-s2', 'v-s3'][Math.min(3, stg)];
  const lbl = stg === 0 ? '&lt;50%' : stg === 1 ? '50–79%' : stg === 2 ? '80–89%' : '90%+';
  return `<span class="sc-virus-pill ${cls}" title="T-Virus Stage ${stg}: ${t.virus_min_pct}–${t.virus_max_pct}%">${lbl}</span>`;
}
function renderItemTile(it, idx, labelPrefix) {
  if (!it || it.item_category === 'empty' || !it.slot_index) {
    return `<div class="sc-slot empty" title="${esc(labelPrefix)} Slot ${idx + 1}: Empty"></div>`;
  }
  const showCnt = (it.count !== undefined && it.count >= 0) &&
    (it.count > 1 || ['kevin45','handgun','magnum','shotgun','smg','rifle','launcher','magazine','ammo','spray_weapon'].includes(it.item_category));
  const cntBadge = showCnt ? `<span class="sc-cnt">${it.count}</span>` : '';
  const eqTxt = it.equipped ? ' [Equipped]' : '';
  const cntTip = (it.count !== undefined && it.count >= 0) ? ` · Count/Ammo: ${it.count}` : (it.uses_observed > 0 ? ` · Uses: ${it.uses_observed}` : '');
  const idTip = (it.item_id !== undefined && it.item_id >= 0) ? ` · Item 0x${it.item_id.toString(16).toUpperCase()}` : '';
  const tip = `${it.item_name || 'Unknown Item'}${eqTxt}${cntTip} (${labelPrefix} ${idx + 1} · Table Slot #${it.slot_index}${idTip})`;
  return `<div class="sc-slot ${it.equipped ? 'eq' : ''}" title="${esc(tip)}">
    ${itemVectorSvg(it.item_category)}
    ${cntBadge}
  </div>`;
}
function emptySlotSvg() {
  return `<svg viewBox="0 0 36 36" fill="none"><circle cx="18" cy="12" r="5.5" stroke="#4760ad" stroke-width="1.6"/><path d="M8 30c1.3-6.5 5-9.8 10-9.8s8.7 3.3 10 9.8" stroke="#4760ad" stroke-width="1.6" stroke-linecap="round"/></svg>`;
}
const _roomPrevSig = new Map();
const _roomGlowUntil = new Map();
let _hasInitialRooms = false;

function roomStateSignature(r) {
  const mSig = (r.members || []).map(m => `${m.user_id}:${m.slot_index}:${m.telemetry?.dead?1:0}:${m.telemetry?.zombified?1:0}`).join(',');
  const dSig = (r.departed_members || []).map(m => `${m.user_id}:${m.depart_reason}`).join(',');
  return `${r.in_game?1:0}|${r.scenario_id}|${r.difficulty}|${mSig}|${dSig}`;
}
function playerSlotTooltip(m) {
  const hostPart = m.is_host ? ' · host' : '';
  return `${m.username || m.nickname} · in game: ${m.nickname || m.username}${hostPart} · ${m.region}/${m.transport}, UID ${m.user_id}`;
}
function formatCharTag(m) {
  const t = m.telemetry || {};
  const cname = (t.character_name || 'Unassigned').split(' ')[0].toUpperCase();
  const ctag = (t.costume && t.costume > 0) ? `${cname}:${t.costume}` : cname;
  const nick = m.nickname && m.nickname !== m.username ? ` · ${m.nickname}` : '';
  return `${ctag}${nick}`;
}
function renderDepartedSlot(m) {
  const t = m.telemetry || {};
  const reason = m.depart_reason || ((t.dead || t.zombified) ? 'died' : ((t.down || t.dying) ? 'quit_downed' : 'disconnected'));
  const isDied = (reason === 'died');
  const isQuitDown = (reason === 'quit_downed');
  const sec = (isDied && m.died_elapsed_s) ? m.died_elapsed_s : m.departed_elapsed_s;
  const label = isDied
    ? `Died · ${formatDuration(sec)} in`
    : isQuitDown
      ? `Quit while downed · ${formatDuration(sec)} in`
      : `Disconnected · ${formatDuration(sec)} in`;
  return `<div class="surv-card departed" title="${esc(playerSlotTooltip(m))}">
    <div class="sc-top">
      <div class="sc-portrait">${portraitSvg(t.character_id, t.npc_model)}</div>
      <div class="sc-ident">
        <div class="sc-name-row">
          <span class="sc-nick">${esc(m.username || m.nickname)}</span>
          ${m.is_host ? '<span class="host-star" title="Room Host">★</span>' : ''}
        </div>
        <div class="sc-char">${esc(formatCharTag(m))}</div>
      </div>
    </div>
    <div class="sc-depart-note ${isDied || isQuitDown ? 'died' : ''}">${esc(label)}</div>
  </div>`;
}
function renderSurvivorCard(m, opts = {}) {
  if (m.disconnected) return renderDepartedSlot(m);
  const t = m.telemetry || {};
  const maxHp = Math.max(1, t.max_hp || 2000);
  const curHp = t.active ? Math.max(0, t.hp || 0) : maxHp;
  const hpPct = t.dead ? 0 : Math.min(100, Math.round((curHp * 100) / maxHp));
  const hpText = !t.active ? `${maxHp} HP` : (t.dead ? 'DEAD' : `${curHp}`);
  const hpTip = t.active
    ? `Vitality: ${curHp} / ${maxHp} HP (${t.condition})`
    : `Lobby Standby — Standard Max HP: ${maxHp}`;
  const shouldPulse = t.active && !t.dead && (t.condition === 'Danger' || t.down || t.poisoned || t.bleeding);

  const locName = t.room_name || (t.active ? `Room ${t.room_id}` : 'Waiting Room');
  const locTip = t.active
    ? `${locName} (Room #${t.room_id} · Pos ${Math.round(t.pos_x)}, ${Math.round(t.pos_y)}, ${Math.round(t.pos_z)})`
    : `${locName} · ${m.region} (${m.transport})`;

  const ailments = [];
  if (t.poisoned) ailments.push('<span class="badge b-poison">POISON</span>');
  if (t.bleeding) ailments.push('<span class="badge b-bleed">BLEED</span>');
  if (t.down && !t.dead) ailments.push('<span class="badge b-danger">DOWN</span>');
  if (t.action === 2) ailments.push('<span class="badge b-info">FIRING</span>');

  const diedNote = (t.active && (t.dead || t.zombified))
    ? `<div class="sc-depart-note died">Died · ${esc(formatDuration(m.died_elapsed_s || 0))} in</div>`
    : '';

  const rawItems = Array.isArray(t.items) ? t.items : [];
  const slots4 = [0, 1, 2, 3].map(i => renderItemTile(rawItems[i], i, 'Inventory')).join('');

  const pName = t.personal_item_name || 'Personal Gear';
  const pTip = t.personal_item_note ? `Personal Equipment: ${pName} — ${t.personal_item_note}` : `Personal Equipment: ${pName}`;
  const personalEq = (t.personal_item_id >= 0 && t.equipped_item_id === t.personal_item_id);
  const personalCnt = (t.character_id === 0 && t.equipped_item_id === 0x190 && t.equipped_ammo >= 0)
    ? `<span class="sc-cnt">${t.equipped_ammo}</span>` : '';
  const personalTile = `<div class="sc-slot personal ${personalEq ? 'eq' : ''}" title="${esc(pTip)}">
    ${itemVectorSvg(t.personal_item_icon || 'tool')}
    ${personalCnt}
  </div>`;

  let packHtml = '';
  if (t.has_backpack) {
    const pArr = Array.isArray(t.pack_items) ? t.pack_items : [];
    const pSlots = [0, 1, 2, 3].map(i => renderItemTile(pArr[i], i, 'Backpack')).join('');
    packHtml = `<div class="sc-pack-row">
      <span class="sc-pack-tag" title="Extra 4-Slot Knapsack">Pack</span>
      <div class="sc-slots4">${pSlots}</div>
    </div>`;
  }

  const kickBtn = opts.isAdmin
    ? `<button class="btn-danger" style="padding:2px 7px;font-size:0.7rem" onclick="kickPlayer(${m.user_id})">Kick</button>`
    : '';

  return `<div class="surv-card" title="${esc(playerSlotTooltip(m))}">
    <div class="sc-top">
      <div class="sc-portrait" title="${esc(t.character_name || 'Survivor')}">${portraitSvg(t.character_id, t.npc_model)}</div>
      <div class="sc-ident">
        <div class="sc-name-row">
          <span class="sc-nick">${esc(m.username || m.nickname)}</span>
          ${m.is_host ? '<span class="host-star" title="Room Host">★</span>' : ''}
        </div>
        <div class="sc-char">${esc(formatCharTag(m))} · <span style="color:var(--muted);font-weight:400">${esc(m.region)}</span></div>
        <div class="sc-loc" title="${esc(locTip)}">${esc(locName)}</div>
      </div>
      ${kickBtn}
    </div>
    <div class="sc-vitals">
      <div class="sc-hp-bar ${shouldPulse ? 'pulse' : ''}" title="${esc(hpTip)}">
        <div class="sc-hp-fill" style="width:${hpPct}%;background:${hpBarColor(t.active ? t.condition : 'Fine')}"></div>
        <div class="sc-hp-text">${esc(hpText)}</div>
      </div>
      ${virusPillHtml(t)}
    </div>
    ${ailments.length ? `<div class="sc-ailments">${ailments.join('')}</div>` : ''}
    ${diedNote}
    <div class="sc-inv-row">
      <div class="sc-slots4">${slots4}</div>
      <div class="sc-sep"></div>
      ${personalTile}
    </div>
    ${packHtml}
  </div>`;
}

function renderRoomCard(r, opts = {}) {
  const sig = roomStateSignature(r);
  const nowMs = Date.now();
  const prev = _roomPrevSig.get(r.room_oid);
  if (_hasInitialRooms && prev !== sig) {
    _roomGlowUntil.set(r.room_oid, nowMs + 9000);
  }
  _roomPrevSig.set(r.room_oid, sig);
  const isChanged = (_roomGlowUntil.get(r.room_oid) || 0) > nowMs;

  const maxP = Math.max(1, Math.min(4, r.max_players || 4));
  const bySlot = new Array(maxP).fill(null);
  for (const dm of (r.departed_members || [])) {
    const s = (dm.slot_index !== undefined && dm.slot_index < maxP) ? dm.slot_index : bySlot.indexOf(null);
    if (s >= 0 && s < maxP) bySlot[s] = {...dm, disconnected: true};
  }
  for (const m of (r.members || [])) {
    const s = (m.slot_index !== undefined && m.slot_index < maxP && (!bySlot[m.slot_index] || bySlot[m.slot_index].disconnected))
      ? m.slot_index : bySlot.findIndex(x => x === null || x.disconnected);
    if (s >= 0 && s < maxP) bySlot[s] = m;
  }

  const slotCards = [];
  for (let i = 0; i < maxP; ++i) {
    if (bySlot[i]) {
      slotCards.push(renderSurvivorCard(bySlot[i], opts));
    } else {
      slotCards.push(`<div class="surv-card empty-slot" title="Free seat">${emptySlotSvg()}<span>Free seat</span></div>`);
    }
  }

  const titleTxt = (r.name && r.name.trim()) ? r.name.trim() : `No title #${r.room_oid}`;
  const modeTags = [];
  if (r.friendly_fire) modeTags.push('<span class="badge b-danger">FF</span>');
  if (r.nightmare) modeTags.push('<span class="badge b-poison">NIGHTMARE</span>');
  if (r.infinity) modeTags.push('<span class="badge b-info">INFINITY</span>');
  if (r.has_password) modeTags.push('<span class="badge b-caution" title="Password Protected">LOCKED</span>');

  const transports = new Set((r.members || []).map(m => m.transport === 'JP-TCP' ? 'KDDI' : 'SNAP'));
  const protoTag = transports.size > 1 ? 'SNAP+KDDI' : (transports.values().next().value || 'SNAP');
  const metaLine2 = `${r.area_name || ('Area ' + r.area_id)} · Slot ${r.slot_id} · ${protoTag}`;

  const waitLim = r.wait_limit_s || 1800;
  const clockMode = r.in_game ? 'up' : 'down';
  const baseSec = r.in_game ? (r.match_elapsed_s || 0) : Math.max(0, waitLim - (r.age_s || 0));
  const stateLabel = r.in_game ? 'PLAYING' : 'STARTS IN';

  const launched = Math.max(r.cur_players || 0, r.launched_players || 0);
  const connSub = (r.in_game && (r.departed_members || []).length > 0)
    ? `<div class="rm-conn-sub">${r.cur_players} of ${launched} connected</div>`
    : `<div class="room-meta">${esc(r.town_name)} · ${r.cur_players}/${maxP} survivors</div>`;

  const closeBtn = opts.isAdmin
    ? `<button class="btn-danger" style="margin-top:4px;padding:3px 8px;font-size:0.72rem" onclick="closeRoom(${r.room_oid})">Close / Reset</button>`
    : '';

  return `<div class="room-box ${isChanged ? 'changed' : ''}">
    <div class="room-top">
      <div>
        <div class="rm-title-line">
          <span>${esc(titleTxt)}</span>
          ${modeTags.join('')}
        </div>
        <div class="rm-sub-line">
          <strong>${esc(r.scenario_name || ('Scenario #' + r.scenario_id))}</strong>
          <span>·</span>
          <span class="${diffClass(r.difficulty)}">${esc(diffName(r.difficulty))}</span>
        </div>
        <div class="rm-meta-line2">${esc(metaLine2)}</div>
      </div>
      <div class="rm-right">
        <div class="rm-state-row">
          <span class="${r.in_game ? 'rm-state-playing' : 'rm-state-open'}">${stateLabel}</span>
          <span class="rm-clock" data-live-clock="1" data-clock-mode="${clockMode}" data-elapsed-base="${baseSec}" data-fetched-ms="${nowMs}">${formatDuration(baseSec)}</span>
        </div>
        ${connSub}
        ${closeBtn}
      </div>
    </div>
    <div class="survivors-grid">${slotCards.join('')}</div>
  </div>`;
}

function tickLiveMatchClocks() {
  const now = Date.now();
  document.querySelectorAll('[data-live-clock="1"]').forEach(el => {
    const base = Number(el.getAttribute('data-elapsed-base') || 0);
    const t0 = Number(el.getAttribute('data-fetched-ms') || now);
    const mode = el.getAttribute('data-clock-mode') || 'up';
    const delta = Math.max(0, Math.floor((now - t0) / 1000));
    const cur = mode === 'down' ? Math.max(0, base - delta) : (base + delta);
    el.textContent = formatDuration(cur);
  });
}
setInterval(tickLiveMatchClocks, 1000);
)JS";

// Assembles the public PS2 Outbreak CRT Status Monitor at GET /players.
inline std::string build_players_dashboard_html() {
    static constexpr std::string_view kHead1 = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>UmbrellaNet — Outbreak Server Status Monitor</title>
<style>
:root {
  --bg: #050824;
  --panel: #091038;
  --panel-alt: #0c154a;
  --border: #2d4296;
  --border-hi: #556fd1;
  --text: #e8eeff;
  --muted: #8ea4e0;
  --crimson: #e11d48;
  --fine: #22c55e;
  --caution: #f59e0b;
  --danger: #ef4444;
  --poison: #a855f7;
  --virus: #38bdf8;
}
* { box-sizing: border-box; }
body {
  margin: 0;
  font-family: ui-sans-serif, system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
  background-color: var(--bg);
  background-image:
    repeating-linear-gradient(0deg, rgba(255,255,255,0.018) 0 1px, transparent 1px 3px),
    linear-gradient(rgba(45, 66, 150, 0.16) 1px, transparent 1px),
    linear-gradient(90deg, rgba(45, 66, 150, 0.16) 1px, transparent 1px),
    radial-gradient(circle at 50% 0%, #101d63 0%, #050824 62%);
  background-size: 100% 3px, 28px 28px, 28px 28px, 100% 100%;
  color: var(--text);
  line-height: 1.42;
  min-height: 100vh;
}
.top-ctrl-bar {
  max-width: 1620px;
  margin: 0 auto;
  padding: 12px 18px 8px;
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  border-bottom: 1px solid rgba(67, 97, 201, 0.4);
}
.online-summary {
  display: flex;
  align-items: baseline;
  gap: 10px;
}
.online-summary strong {
  font-size: 1.15rem;
  letter-spacing: 0.03em;
  color: #f8fafc;
  text-shadow: 0 0 12px rgba(96, 165, 250, 0.45);
}
.online-summary span { color: var(--muted); font-size: 0.8rem; }
.ctrl-right {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 12px;
  font-size: 0.8rem;
}
.btn-grp {
  display: inline-flex;
  border: 1px solid var(--border);
  border-radius: 5px;
  overflow: hidden;
}
.btn-grp button {
  border: 0;
  border-right: 1px solid var(--border);
  border-radius: 0;
  background: rgba(9, 16, 56, 0.85);
  color: var(--muted);
  padding: 5px 10px;
  cursor: pointer;
  font-size: 0.77rem;
  font-weight: 700;
}
.btn-grp button:last-child { border-right: 0; }
.btn-grp button.active {
  background: linear-gradient(180deg, #27429c 0%, #192b6e 100%);
  color: #ffffff;
}
.live-ind {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 4px 11px;
  border-radius: 999px;
  background: rgba(6, 26, 24, 0.85);
  border: 1px solid rgba(74, 222, 128, 0.48);
  color: #bbf7d0;
  font-size: 0.75rem;
  font-weight: 700;
}
.live-ecg { width: 52px; height: 16px; display: block; overflow: visible; }
.live-ecg .ecg-bg { fill: none; stroke: rgba(74, 222, 128, 0.22); stroke-width: 1.5; }
.live-ecg .ecg-trace {
  fill: none;
  stroke: #4ade80;
  stroke-width: 1.9;
  stroke-linecap: round;
  stroke-linejoin: round;
  stroke-dasharray: 42 78;
  filter: drop-shadow(0 0 4px rgba(74, 222, 128, 0.85));
  animation: ecgSweep 1.75s linear infinite;
}
.lobby-user {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding: 4px 4px;
  font-size: 0.8rem;
  color: #e2e8f0;
}
.lobby-user-left {
  display: flex;
  align-items: center;
  gap: 7px;
  min-width: 0;
}
.lobby-avatar {
  width: 24px;
  height: 24px;
  flex: 0 0 24px;
  border-radius: 4px;
  background: rgba(20, 34, 96, 0.85);
  border: 1px solid #354da8;
  display: flex;
  align-items: center;
  justify-content: center;
}
.lobby-avatar svg { width: 21px; height: 21px; display: block; }
.lobby-user small { color: #7e96d6; font-size: 0.72rem; white-space: nowrap; }
.chk-label {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  cursor: pointer;
  color: #cbd5e1;
  user-select: none;
}
main.modules-wrap {
  max-width: 1620px;
  margin: 0 auto;
  padding: 14px 18px 44px;
  display: grid;
  grid-template-columns: 1fr;
  gap: 18px;
}
main.modules-wrap.side-by-side {
  grid-template-columns: repeat(2, minmax(0, 1fr));
}
.game-mod-frame {
  background: rgba(7, 12, 44, 0.86);
  border: 1px solid var(--border);
  box-shadow: inset 0 0 0 1px rgba(85, 111, 209, 0.34), 0 8px 28px rgba(0, 0, 0, 0.55);
  border-radius: 8px;
  overflow: hidden;
}
.mod-banner {
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 10px 15px;
  background: linear-gradient(180deg, #243884 0%, #101b52 55%, #0a1138 100%);
  border-bottom: 1px solid var(--border-hi);
}
.mod-banner h2 {
  margin: 0;
  font-size: 1.02rem;
  font-weight: 800;
  letter-spacing: 0.05em;
  text-transform: uppercase;
  background: linear-gradient(180deg, #ffffff 0%, #a5b4fc 100%);
  -webkit-background-clip: text;
  -webkit-text-fill-color: transparent;
  text-shadow: 0 0 18px rgba(147, 197, 253, 0.35);
}
.mod-online-pill {
  padding: 2px 10px;
  border-radius: 999px;
  background: rgba(14, 26, 78, 0.9);
  border: 1px solid #556fd1;
  font-size: 0.76rem;
  font-weight: 800;
  color: #bae6fd;
}
.mod-body {
  padding: 13px;
  display: grid;
  grid-template-columns: 235px minmax(0, 1fr);
  gap: 14px;
}
.mod-body.vertical {
  grid-template-columns: 1fr;
}
.mod-games-cols {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 14px;
}
.mod-body.vertical .mod-games-cols {
  grid-template-columns: 1fr;
}
.lobby-panel {
  background: rgba(6, 10, 36, 0.72);
  border: 1px solid #23367d;
  border-radius: 6px;
  padding: 9px;
}
.lobby-group { margin-bottom: 9px; }
.lobby-group:last-child { margin-bottom: 0; }
.lobby-area-hdr {
  font-size: 0.71rem;
  font-weight: 800;
  text-transform: uppercase;
  letter-spacing: 0.05em;
  color: #93c5fd;
  padding-bottom: 3px;
  margin-bottom: 4px;
  border-bottom: 1px solid rgba(67, 97, 201, 0.3);
}
.lobby-user {
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 3px 4px;
  font-size: 0.8rem;
  color: #e2e8f0;
}
.lobby-user small { color: var(--muted); font-size: 0.7rem; }
.badge {
  display: inline-flex;
  align-items: center;
  padding: 1px 6px;
  border-radius: 4px;
  font-size: 0.67rem;
  font-weight: 800;
  letter-spacing: 0.03em;
  border: 1px solid transparent;
}
.b-fine { background: rgba(34, 197, 94, 0.16); color: #86efac; border-color: rgba(34, 197, 94, 0.4); }
.b-caution { background: rgba(245, 158, 11, 0.16); color: #fcd34d; border-color: rgba(245, 158, 11, 0.4); }
.b-danger { background: rgba(239, 68, 68, 0.18); color: #fca5a5; border-color: rgba(239, 68, 68, 0.45); }
.b-poison { background: rgba(168, 85, 247, 0.2); color: #e9d5ff; border-color: rgba(168, 85, 247, 0.45); }
.b-bleed { background: rgba(225, 29, 72, 0.22); color: #fecdd3; border-color: rgba(225, 29, 72, 0.5); }
.b-info { background: rgba(56, 189, 248, 0.14); color: #bae6fd; border-color: rgba(56, 189, 248, 0.35); }
.empty { color: #6c82c4; font-size: 0.8rem; padding: 6px 3px; font-style: italic; }
@media (max-width: 1120px) {
  main.modules-wrap.side-by-side { grid-template-columns: 1fr; }
  .mod-body { grid-template-columns: 1fr; }
  .mod-games-cols { grid-template-columns: 1fr; }
}
)HTML";

    static constexpr std::string_view kBody2 = R"HTML(
</style>
</head>
<body>
<div class="top-ctrl-bar">
  <div class="online-summary">
    <strong id="tot-online">0 players online</strong>
    <span>UmbrellaNet Cross-Region Status (US/PAL SNAP &amp; JP cnLBS)</span>
  </div>
  <div class="ctrl-right">
    <div style="display:flex;align-items:center;gap:6px">
      <span style="color:var(--muted)">Layout:</span>
      <div class="btn-grp">
        <button id="btn-horiz" class="active" onclick="setLayoutMode('horizontal')">Horizontal</button>
        <button id="btn-vert" onclick="setLayoutMode('vertical')">Vertical</button>
      </div>
    </div>
    <label class="chk-label">
      <input type="checkbox" id="chk-sbs" onchange="toggleSideBySide(this.checked)">
      <span>File #1 and File #2 side by side</span>
    </label>
    <div class="live-ind">
      <svg class="live-ecg" viewBox="0 0 58 18" aria-hidden="true">
        <polyline class="ecg-bg" points="0,10 14,10 18,4 22,15 26,2 30,13 34,10 58,10"/>
        <polyline class="ecg-trace" points="0,10 14,10 18,4 22,15 26,2 30,13 34,10 58,10"/>
      </svg>
      <span id="live-stamp">LIVE · connecting...</span>
    </div>
  </div>
</div>

<main id="mods-root" class="modules-wrap"></main>

<script>
let layoutMode = localStorage.getItem('unet_status_layout') || 'horizontal';
let sideBySide = localStorage.getItem('unet_status_sbs') === '1';
let lastStatus = null;
let lastGlobalSig = '';
let lastChangeStamp = '';
)HTML";

    static constexpr std::string_view kFoot3 = R"HTML(
function syncControlState() {
  document.getElementById('btn-horiz').classList.toggle('active', layoutMode === 'horizontal');
  document.getElementById('btn-vert').classList.toggle('active', layoutMode === 'vertical');
  document.getElementById('chk-sbs').checked = sideBySide;
  document.getElementById('mods-root').classList.toggle('side-by-side', sideBySide);
}
function setLayoutMode(mode) {
  layoutMode = mode;
  localStorage.setItem('unet_status_layout', mode);
  syncControlState();
  if (lastStatus) renderAllModules(lastStatus);
}
function toggleSideBySide(on) {
  sideBySide = Boolean(on);
  localStorage.setItem('unet_status_sbs', sideBySide ? '1' : '0');
  syncControlState();
}

function renderModulePanel(titleText, mod) {
  const players = mod.players || [];
  const rooms = mod.rooms || [];
  const lobbyPlayers = players.filter(p => !p.room_oid);
  const openGames = rooms.filter(r => !r.in_game);
  const activeGames = rooms.filter(r => r.in_game);

  let lobbyHtml = '';
  if (lobbyPlayers.length === 0) {
    lobbyHtml = '<div class="empty">Nobody in the lobby</div>';
  } else {
    const groups = new Map();
    for (const lp of lobbyPlayers) {
      const rawCh = lp.channel_name || 'Lobby';
      const parts = rawCh.split(' / ');
      const town = parts[0] || 'Lobby';
      const areaName = parts[1] || rawCh;
      if (!groups.has(town)) groups.set(town, []);
      groups.get(town).push({...lp, _areaName: areaName});
    }
    for (const [town, list] of groups.entries()) {
      lobbyHtml += `<div class="lobby-group">
        <div class="lobby-area-hdr">${esc(town)}</div>
        ${list.map(u => {
          const cid = (u.telemetry && u.telemetry.character_id >= 0) ? u.telemetry.character_id : -1;
          const tip = `${u.username || u.nickname} · ${u.region}/${u.transport}, UID ${u.user_id}`;
          return `<div class="lobby-user" title="${esc(tip)}">
            <div class="lobby-user-left">
              <div class="lobby-avatar">${portraitSvg(cid, 0)}</div>
              <span>${esc(u.username || u.nickname)}</span>
            </div>
            <small>${esc(u._areaName)}</small>
          </div>`;
        }).join('')}
      </div>`;
    }
  }

  const openHtml = openGames.length === 0
    ? '<div class="empty">No open games waiting</div>'
    : `<div class="rooms-grid">${openGames.map(r => renderRoomCard(r, { isAdmin: false })).join('')}</div>`;
  const progHtml = activeGames.length === 0
    ? '<div class="empty">No games in progress</div>'
    : `<div class="rooms-grid">${activeGames.map(r => renderRoomCard(r, { isAdmin: false })).join('')}</div>`;

  return `<section class="game-mod-frame">
    <div class="mod-banner">
      <h2>${esc(titleText)}</h2>
      <span class="mod-online-pill">${mod.online_players || 0} online</span>
    </div>
    <div class="mod-body ${layoutMode === 'vertical' ? 'vertical' : ''}">
      <aside class="lobby-panel">
        <div class="crt-scan-hdr">
          <span>In Lobby</span>
          <span class="cnt-pill">${lobbyPlayers.length}</span>
        </div>
        ${lobbyHtml}
      </aside>
      <div class="mod-games-cols">
        <div>
          <div class="crt-scan-hdr">
            <span>Open Games</span>
            <span class="cnt-pill">${openGames.length}</span>
          </div>
          ${openHtml}
        </div>
        <div>
          <div class="crt-scan-hdr">
            <span>In Progress</span>
            <span class="cnt-pill">${activeGames.length}</span>
          </div>
          ${progHtml}
        </div>
      </div>
    </div>
  </section>`;
}

function renderAllModules(st) {
  const m1 = (st.modules && st.modules.reobf1) || {};
  const m2 = (st.modules && st.modules.reobf2) || {};
  const tot = (m1.online_players || 0) + (m2.online_players || 0);
  document.getElementById('tot-online').textContent = `${tot} player${tot === 1 ? '' : 's'} online`;
  const panels = [];
  if (m1.enabled !== false) panels.push(renderModulePanel('File #1 online', m1));
  if (m2.enabled !== false) panels.push(renderModulePanel('File #2 online', m2));
  document.getElementById('mods-root').innerHTML = panels.join('');
}

function computeGlobalChangeSig(st) {
  const mods = [st.modules?.reobf1, st.modules?.reobf2].filter(Boolean);
  return mods.map(m => {
    const p = (m.players || []).map(u => `${u.user_id}:${u.channel_oid}:${u.room_oid}`).join(',');
    const r = (m.rooms || []).map(roomStateSignature).join(';');
    return `${p}#${r}`;
  }).join('||');
}

async function refreshPlayers() {
  try {
    const res = await fetch('/api/status');
    const st = await res.json();
    lastStatus = st;
    const gSig = computeGlobalChangeSig(st);
    if (gSig !== lastGlobalSig) {
      lastGlobalSig = gSig;
      const now = new Date();
      const hh = String(now.getHours()).padStart(2, '0');
      const mm = String(now.getMinutes()).padStart(2, '0');
      const ss = String(now.getSeconds()).padStart(2, '0');
      lastChangeStamp = `${hh}:${mm}:${ss}`;
      renderAllModules(st);
      _hasInitialRooms = true;
    } else if (!_hasInitialRooms) {
      renderAllModules(st);
      _hasInitialRooms = true;
    } else {
      // Refresh live HP/virus/inventory telemetry in-place while preserving smooth client clocks when only packets updated
      renderAllModules(st);
    }
    document.getElementById('live-stamp').textContent = `LIVE · Last change ${lastChangeStamp || '--:--:--'}`;
  } catch (err) {
    console.error(err);
  }
}

syncControlState();
refreshPlayers();
setInterval(refreshPlayers, 2000);
</script>
</body>
</html>
)HTML";

    std::string out;
    out.reserve(kHead1.size() + kSurvivorCardCss.size() + kBody2.size() + kSurvivorCardJsPart1.size() +
                kSurvivorCardJsPart2.size() + kSurvivorCardJsPart3.size() + kFoot3.size());
    out.append(kHead1);
    out.append(kSurvivorCardCss);
    out.append(kBody2);
    out.append(kSurvivorCardJsPart1);
    out.append(kSurvivorCardJsPart2);
    out.append(kSurvivorCardJsPart3);
    out.append(kFoot3);
    return out;
}

}  // namespace umbrellanet
