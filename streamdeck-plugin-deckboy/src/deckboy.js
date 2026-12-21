// deckboy.js — one long-lived TCP connection to Deckboy, shared by every key.
//
// Every key on the deck talks to the same instance, so they share one socket
// rather than opening their own. A Stream Deck page can hold thirty keys and
// thirty sockets to the same port is thirty times the reconnect storm when the
// application restarts between shows.
//
// RECONNECTS ON ITS OWN, because Deckboy is the thing being restarted. An
// operator relaunches it mid-setup and expects the deck to come back without
// touching anything; a plugin that gave up on the first refusal would need
// unplugging to recover.

import net from 'node:net'
import { EventEmitter } from 'node:events'

const RETRY_MS = 2000
const STATUS_MS = 500
// How long a key waits for Deckboy's OK or ERR before it says the press was
// not answered. The desk runs a command on its next frame, so a healthy one
// answers in well under this.
const ANSWER_MS = 3000

export class DeckboyLink extends EventEmitter {
	constructor() {
		super()
		this.host = '127.0.0.1'
		this.port = 5510
		this.socket = null
		this.connected = false
		this.buffer = ''
		this.retryTimer = null
		this.statusTimer = null
		this.status = {}
		this.pending = null
		this.stopped = false
		// Presses waiting for their OK or ERR, oldest first. Deckboy answers a
		// connection's commands in the order they came, and STATUS (the only
		// thing sent without a press) answers with report lines, never OK or
		// ERR, so the next OK or ERR is the oldest press's answer.
		this.awaiting = []
		this.answerMs = ANSWER_MS
	}

	// Called whenever a key's settings name a different machine. Reconnects
	// only when something actually changed, so retyping a port in the property
	// inspector does not drop a live connection on every keystroke.
	configure(host, port) {
		const nextHost = (host || '127.0.0.1').trim() || '127.0.0.1'
		const nextPort = Number(port) || 5510
		if (nextHost === this.host && nextPort === this.port && this.socket) return
		this.host = nextHost
		this.port = nextPort
		this.connect()
	}

	connect() {
		this.stopped = false
		this.close()
		const socket = net.createConnection({ host: this.host, port: this.port })
		this.socket = socket
		socket.setEncoding('utf8')
		socket.on('connect', () => {
			this.connected = true
			this.emit('connected')
			this.startStatusPolling()
		})
		socket.on('data', (chunk) => this.onData(chunk))
		// error and close both land here; one retry timer, not two.
		socket.on('error', () => this.dropped())
		socket.on('close', () => this.dropped())
	}

	dropped() {
		if (!this.connected && !this.socket) return
		this.connected = false
		this.socket = null
		this.stopStatusPolling()
		this.settleAll(false)
		this.emit('disconnected')
		if (this.stopped) return
		clearTimeout(this.retryTimer)
		this.retryTimer = setTimeout(() => this.connect(), RETRY_MS)
	}

	close() {
		clearTimeout(this.retryTimer)
		this.stopStatusPolling()
		this.settleAll(false)
		if (this.socket) {
			this.socket.removeAllListeners()
			this.socket.destroy()
			this.socket = null
		}
		this.connected = false
	}

	shutdown() {
		this.stopped = true
		this.close()
	}

	// With onAnswer, it is called once: true for Deckboy's OK, false for its
	// ERR, for a dropped connection or for no answer in ANSWER_MS. A key used
	// to show its tick the moment the line was written, so a TAKE of a cue
	// that is not there, or one refused for want of a passphrase, looked done.
	send(command, onAnswer) {
		const line = String(command || '').trim()
		if (!line) return false
		if (!this.connected || !this.socket) return false
		if (onAnswer) {
			const entry = { onAnswer, timer: null }
			entry.timer = setTimeout(() => {
				const at = this.awaiting.indexOf(entry)
				if (at >= 0) this.awaiting.splice(at, 1)
				onAnswer(false)
			}, this.answerMs)
			this.awaiting.push(entry)
		}
		this.socket.write(line + '\n')
		return true
	}

	settle(ok) {
		const entry = this.awaiting.shift()
		if (!entry) return
		clearTimeout(entry.timer)
		entry.onAnswer(ok)
	}

	settleAll(ok) {
		while (this.awaiting.length) this.settle(ok)
	}

	// Deckboy answers line by line. STATUS comes back as a header line
	// (DECKBOY_0.01 focus=2 decks=3 ...), then one DECK n line per playlist,
	// then OUTPUT lines. The header and the DECK lines drive the key titles;
	// every other line that is not a reply (OUTPUT ...) is skipped, so the
	// last line of a STATUS no longer replaces what the first ones said.
	onData(chunk) {
		this.buffer += chunk
		let cut
		while ((cut = this.buffer.indexOf('\n')) >= 0) {
			const line = this.buffer.slice(0, cut).trim()
			this.buffer = this.buffer.slice(cut + 1)
			if (!line) continue
			if (line.startsWith('DECKBOY_')) {
				this.pending = { ...parseStatus(line), decks: {} }
				continue
			}
			const deck = /^DECK (\d+) /.exec(line)
			if (deck && line.includes('=')) {
				if (!this.pending) this.pending = { decks: {} }
				this.pending.decks[deck[1]] = parseStatus(line)
				this.status = this.pending
				this.emit('status', this.status)
				continue
			}
			if (/^OK\b/.test(line)) this.settle(true)
			else if (/^ERR\b/.test(line)) this.settle(false)
			if (/^(OK|ERR)\b/.test(line) || !line.includes('=')) this.emit('reply', line)
		}
	}

	startStatusPolling() {
		this.stopStatusPolling()
		this.statusTimer = setInterval(() => this.send('STATUS'), STATUS_MS)
		this.send('STATUS')
	}

	stopStatusPolling() {
		clearInterval(this.statusTimer)
		this.statusTimer = null
	}
}

// One line of `key=value key=value` into an object. Values keep their text:
// a timecode is not a number and turning it into one loses the frames. A
// quoted value (name="Main stage") is one value, spaces and all.
export function parseStatus(line) {
	const out = {}
	for (const m of String(line).matchAll(/(?:^|\s)([A-Za-z_][\w]*)=("([^"]*)"|\S*)/g)) {
		out[m[1]] = m[3] !== undefined ? m[3] : m[2]
	}
	return out
}

// What a transport key should say under it. Deliberately short: a Stream Deck
// key is 72 pixels and a title that wraps to three lines says less than one
// that says "LIVE". It reads the FOCUSED playlist's status=, which is where
// the desk says it (DECK n ... status=Playing). It used to look for a
// state= field the desk never sends, so every key read "ready".
export function transportTitle(status) {
	if (!status || Object.keys(status).length === 0) return 'offline'
	const decks = status.decks || {}
	const deck = decks[status.focus] || decks['1'] || {}
	const state = String(deck.status || '')
	switch (state.toLowerCase()) {
		case 'playing':
			return 'LIVE'
		case 'paused':
			return 'HELD'
		case 'stopped':
			return 'STOP'
		default:
			return state || 'ready'
	}
}
