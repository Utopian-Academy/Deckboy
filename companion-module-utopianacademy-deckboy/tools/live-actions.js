/*
 * Live actions -- press the module's buttons at a running Deckboy, and stop at
 * the first one Deckboy refuses. The wiring tests say what each action sends;
 * only the desk can say whether it takes it.
 *
 *   node tools/live-actions.js [host] [port]
 *
 * It changes the show that is open, so it wants a spare one:
 * tools/check_companion_live.py (in the Deckboy repository) starts a desk of
 * its own, with two playlists and a clip on air on the first.
 */

import net from 'node:net'

import { buildActions } from '../src/actions.js'
import { expectedReportLines, parseStatus } from '../src/protocol.js'
import { buildVariableValues } from '../src/variables.js'

const host = process.argv[2] ?? '127.0.0.1'
const port = Number.parseInt(process.argv[3] ?? '5510', 10)

const socket = net.createConnection({ host, port })
socket.setEncoding('utf8')
let buffer = ''
let wake = () => {}
socket.on('data', (chunk) => {
	buffer += chunk
	wake()
})
const fail = (why) => {
	console.error(`FAIL ${why}`)
	process.exit(1)
}
socket.on('error', (err) => fail(err.message))
setTimeout(() => fail('took longer than two minutes'), 120000).unref()

async function lines(enough) {
	for (;;) {
		const have = buffer.split(/\r?\n/).slice(0, -1)
		if (enough(have)) {
			buffer = ''
			return have
		}
		await new Promise((resolve) => (wake = resolve))
	}
}
async function status() {
	socket.write('STATUS\n')
	const report = await lines((have) => have.length > 0 && have.length >= (expectedReportLines(have[0]) ?? 1))
	const state = parseStatus(report.join('\n'))
	state.connected = true
	return state
}

const self = { state: await status(), sent: [], log: (level, text) => self.warned.push(`${level}: ${text}`), warned: [] }
self.sendCommand = (command) => self.sent.push(command)
const actions = buildActions(self)
let pressed = 0

async function press(id, options = {}, refusal = undefined) {
	self.state = await status()
	self.sent = []
	self.warned = []
	const defaults = Object.fromEntries((actions[id].options ?? []).map((o) => [o.id, o.default]))
	await actions[id].callback({ options: { ...defaults, ...options } })
	if (self.sent.length === 0) fail(`${id} sent nothing (${self.warned.join('; ')})`)
	for (const command of self.sent) {
		socket.write(`${command}\n`)
		const [reply] = await lines((have) => have.length > 0)
		const ok = reply.startsWith('OK') || (refusal && refusal.test(reply))
		console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${id}: ${command} -> ${reply.slice(0, 110)}`)
		if (!ok) fail(`Deckboy refused ${id}`)
	}
	pressed += 1
}
async function reads(what, want) {
	const until = Date.now() + 5000
	for (;;) {
		const values = buildVariableValues(await status())
		const now = Object.fromEntries(Object.keys(want).map((key) => [key, values[key]]))
		if (Object.entries(want).every(([key, value]) => (value instanceof RegExp ? value.test(now[key]) : now[key] === value))) {
			console.log(`  ok   ${what}: ${JSON.stringify(now)}`)
			return
		}
		if (Date.now() > until) fail(`${what}: wanted ${JSON.stringify(want)}, got ${JSON.stringify(now)}`)
		await new Promise((resolve) => setTimeout(resolve, 100))
	}
}

// DJ decks
await press('vj_mode', { state: 'on' })
await press('vj_mix', { value: 0.25 })
await press('vj_sound', { curve: 'cut' })
await press('vj_bpm', { value: 128 })
await reads('the VJ bar', { vj: 'on', vj_mix: '25', vj_sound: 'cut', vj_bpm: '128' })
await press('deck_eq', { deck: 2, band: 'low', what: 'toggle' })
await reads('a kill', { deck2_eq_low: 'kill', deck1_eq_low: '0' })
await press('deck_eq', { deck: 2, band: 'low', what: 'toggle' })
await reads('and back', { deck2_eq_low: '0' })
await press('deck_eq', { deck: 1, band: 'high', what: 'level', db: -3 })
await reads('a level', { deck1_eq_high: '-3' })
await press('deck_eq_flat', { deck: 1 })
await reads('flat', { deck1_eq_high: '0' })
await press('tempo', { deck: 1, what: 'set', bpm: 120 })
await reads("the track's tempo", { deck1_bpm: '120' })
await press('tempo', { deck: 1, what: 'double' })
await press('tempo', { deck: 1, what: 'half' })
await press('tempo', { deck: 1, what: 'sync' })
await press('tempo', { deck: 1, what: 'detect' })

// Turntables
await press('turntable', { deck: 1, what: 'on' })
await press('turntable_look', { deck: 1, pressing: 'cherry' })
await press('turntable_nudge', { deck: 1, turns: 0.02 })
await reads('a turntable', { deck1_turntable: /^(on|held)$/ })
for (let tries = 0; tries < 60; tries += 1) {
	// the clip is made ready for the platter: longer on a busy machine
	socket.write('TURNTABLE 1 STATUS\n')
	const [reply] = await lines((have) => have.length > 0)
	if (reply.includes('ready=yes')) break
	await new Promise((resolve) => setTimeout(resolve, 500))
}
await press('turntable', { deck: 1, what: 'hold' })
await reads('held', { deck1_turntable: 'held' })
await press('turntable', { deck: 1, what: 'release' })
await reads('let go', { deck1_turntable: 'on' })
await press('turntable', { deck: 1, what: 'needle_on' }, /input/i)
await press('turntable', { deck: 1, what: 'needle_off' })
await press('turntable', { deck: 1, what: 'off' })
await reads('no turntable', { deck1_turntable: 'off' })
await press('vj_mode', { state: 'off' })

// The music tracker
socket.write('MUSIC NEW\n')
await lines((have) => have.length > 0)
socket.write('MUSIC SENDS ADD Echo\n')
await lines((have) => have.length > 0)
await press('tracker_bpm', { value: 140 })
await press('tracker_view', { view: 'mix' })
await press('tracker_pan', { channel: 1, pan: -40 })
await press('tracker_send', { channel: 1, send: 1, value: 50 })
await press('tracker_level', { strip: 'MASTER', db: -6 })
await press('tracker_channel', { channel: 1, what: 'toggle' })
await press('tracker_song', { what: 'pattern' })
await reads('the pattern', { tracker: 'pattern' })
await press('tracker_song', { what: 'stop' })
await reads('and stopped', { tracker: 'stopped' })
await press('tracker_view', { view: 'pattern' })

// Scores, cue endings, the desk
await press('score_set', { field: 'Home Score', value: '14' })
await press('score_clear')
await press('end_action', { deck: 1, action: 'goto', target: '1' })
await press('end_action', { deck: 1, action: 'inherit' })
await press('routing_map', { state: 'open' })
await press('routing_map', { state: 'close' })
await press('output_scopes', { panel: 'waveform' })
await press('output_scopes', { panel: 'desk' })
await press('face', { what: 'talk_quiet' })
await press('face', { what: 'talk_both' })
await press('face', { what: 'moods_on' })
// A sound in the room: two named outputs to make one
for (const line of ['OUTPUTS ADD FRONT CH 1-2', 'PATCH 1 FRONT 0']) {
	socket.write(`${line}\n`)
	const [reply] = await lines((have) => have.length > 0)
	if (!reply.startsWith('OK')) fail(`${line}: ${reply}`)
}
await press('room_place', { deck: 1, x: -40, y: 60, seconds: 0 })
await reads('its place', { deck1_room: '-40,60' })
await press('room_spread', { deck: 1, spread: 20 })
await press('room_state', { deck: 1, what: 'stop' })
await press('room_state', { deck: 1, what: 'off' })
await reads('out of the room', { deck1_room: 'off' })
await press('live_upscale', { deck: 1, state: 'on' }, /video file cue/i)
await press('upscale', { deck: 1, scale: '2', model: 'animation' }, /upscal|video|Real-ESRGAN/i)
// The encoder, its queue held so that nothing is made
await press('encode_goal', { goal: 'small' })
await press('encode_preset', { name: 'proxy' })
await press('encode_queue', { what: 'pause' })
await press('encode_convert', { deck: 1, which: 'selected' }, /video|encoder|ffmpeg/i)
await press('encode_convert', { which: 'all' }, /nothing|video|encoder|ffmpeg/i)
await press('encode_back', { deck: 1 }, /original/i)
await press('encode_queue', { what: 'cancel' })
await press('encode_queue', { what: 'pause' })
await press('sutekh_add')
await press('sutekh_machine_lfo', { machine: '11', control: 'glow', what: 'on' })
await press('sutekh_machine_lfo', { machine: '11', control: 'glow', what: 'rate', value: '0.5' })

console.log(`\nOK: Deckboy took ${pressed} presses`)
process.exit(0)
