// What can be proved without a Stream Deck and without Deckboy running.
//
// The plugin's own WebSocket half needs Stream Deck to exercise it, but the
// parts that decide WHAT to send and WHAT a key should say are ordinary
// functions, and those are where the mistakes live: a wrong command string is
// a key that quietly does nothing on a show.

import { test } from 'node:test'
import assert from 'node:assert/strict'
import net from 'node:net'
import { parseStatus, transportTitle, DeckboyLink } from '../src/deckboy.js'

test('a STATUS line becomes fields', () => {
	const s = parseStatus('state=playing deck=1 tc=00:01:02:03 output_fps=59.9')
	assert.equal(s.state, 'playing')
	assert.equal(s.deck, '1')
	// Timecode keeps its text: turned into a number it loses the frames.
	assert.equal(s.tc, '00:01:02:03')
	assert.equal(s.output_fps, '59.9')
})

test('rubbish in a STATUS line is skipped, not guessed at', () => {
	const s = parseStatus('state=playing garbage =novalue also')
	assert.equal(s.state, 'playing')
	assert.equal(Object.keys(s).length, 1)
})

test('a quoted value is one value, spaces and all', () => {
	const s = parseStatus('DECK 1 name="Main stage" status=Playing selected=3')
	assert.equal(s.name, 'Main stage')
	assert.equal(s.status, 'Playing')
	assert.equal(s.selected, '3')
})

test('a key says what the focused playlist is doing', () => {
	const on = (status, focus = '1') => ({ focus, decks: { 1: { status }, 2: { status: 'Stopped' } } })
	assert.equal(transportTitle(on('Playing')), 'LIVE')
	assert.equal(transportTitle(on('Paused')), 'HELD')
	assert.equal(transportTitle(on('Stopped')), 'STOP')
	assert.equal(transportTitle(on('Playing', '2')), 'STOP')
	// Nothing known is not the same as stopped, and must not read as it.
	assert.equal(transportTitle({}), 'offline')
})

test('a command is refused rather than queued when nothing is connected', () => {
	const link = new DeckboyLink()
	assert.equal(link.send('TAKE'), false)
	link.shutdown()
})

test('it connects, sends, and reads a status line back', async () => {
	const received = []
	const accepted = []
	const server = net.createServer((socket) => {
		accepted.push(socket)
		socket.setEncoding('utf8')
		socket.on('data', (chunk) => {
			for (const line of chunk.split('\n')) {
				const trimmed = line.trim()
				if (!trimmed) continue
				received.push(trimmed)
				if (trimmed === 'STATUS') {
					// What the desk really sends: a header, a line per playlist, the
					// outputs. The OUTPUT line comes last and must not win.
					socket.write('DECKBOY_0.01 focus=1 decks=1 desk="Main"\n' +
						'DECK 1 name="Deck 1" status=Playing selected=1 active=1\n' +
						'OUTPUT 1 name="Output 1" enabled=1 status=ok\n')
				}
			}
		})
	})
	await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
	const port = server.address().port

	const link = new DeckboyLink()
	const status = new Promise((resolve) => link.once('status', resolve))
	link.configure('127.0.0.1', port)
	await new Promise((resolve) => link.once('connected', resolve))

	assert.equal(link.send('TAKE 3'), true)
	const fields = await status
	assert.equal(fields.decks['1'].status, 'Playing')
	assert.equal(transportTitle(link.status), 'LIVE')
	assert.ok(received.includes('STATUS'), 'polls for status on connect')
	assert.ok(received.includes('TAKE 3'), 'sends the command it was given')

	link.shutdown()
	// The server's own sockets have to go too: net.Server.close() waits for
	// live connections, and the reconnect test deliberately leaves one open.
	for (const s of accepted) s.destroy()
	await new Promise((resolve) => server.close(resolve))
})

test('a key hears OK, ERR or nothing, in the order it pressed', async () => {
	// What the desk does: every command gets one OK or ERR, in order; STATUS
	// gets its report and no OK. SILENT stands for a desk that never answers.
	const accepted = []
	const server = net.createServer((socket) => {
		accepted.push(socket)
		socket.setEncoding('utf8')
		let pending = ''
		socket.on('data', (chunk) => {
			pending += chunk
			let cut
			while ((cut = pending.indexOf('\n')) >= 0) {
				const line = pending.slice(0, cut).trim()
				pending = pending.slice(cut + 1)
				if (line === 'STATUS') socket.write('DECKBOY_0.01 focus=1 decks=1\nDECK 1 status=Stopped\n')
				else if (line === 'TAKE 3') socket.write('OK TAKE: cue 3\n')
				else if (line === 'TAKE 99') socket.write('ERR TAKE: no cue 99\n')
			}
		})
	})
	await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
	const port = server.address().port

	const link = new DeckboyLink()
	link.answerMs = 200
	link.configure('127.0.0.1', port)
	await new Promise((resolve) => link.once('connected', resolve))

	const answer = (command) => new Promise((resolve) => assert.equal(link.send(command, resolve), true))
	const [good, bad, silent] = await Promise.all([answer('TAKE 3'), answer('TAKE 99'), answer('SILENT')])
	assert.equal(good, true, 'OK shows the tick')
	assert.equal(bad, false, 'ERR shows the alert')
	assert.equal(silent, false, 'no answer at all is not a tick either')

	// A dropped connection answers every waiting press, with an alert.
	const lost = answer('SILENT')
	link.shutdown()
	assert.equal(await lost, false)

	for (const s of accepted) s.destroy()
	await new Promise((resolve) => server.close(resolve))
})

// A stand-in desk with a passphrase set: nothing but ERR AUTH until it hears
// the right one, OK AUTH for it, and ERR AUTH: wrong passphrase otherwise.
async function lockedDesk(passphrase) {
	const accepted = []
	const heard = []
	const server = net.createServer((socket) => {
		accepted.push(socket)
		socket.setEncoding('utf8')
		let authed = false
		let pending = ''
		socket.on('data', (chunk) => {
			pending += chunk
			let cut
			while ((cut = pending.indexOf('\n')) >= 0) {
				const line = pending.slice(0, cut).trim()
				pending = pending.slice(cut + 1)
				heard.push(line)
				if (line.startsWith('AUTH ')) {
					authed = line.slice(5) === passphrase
					socket.write(authed ? 'OK AUTH\n' : 'ERR AUTH: wrong passphrase\n')
				} else if (!authed) socket.write('ERR AUTH: send AUTH <passphrase> first\n')
				else if (line === 'STATUS') socket.write('DECKBOY_0.01 focus=1 decks=1\nDECK 1 status=Paused\n')
				else socket.write('OK ' + line + '\n')
			}
		})
	})
	await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
	const stop = async () => {
		for (const s of accepted) s.destroy()
		await new Promise((resolve) => server.close(resolve))
	}
	return { port: server.address().port, heard, stop }
}

test('with the passphrase, a locked desk answers and the key reads its state', async () => {
	const desk = await lockedDesk('show-night-42')
	const link = new DeckboyLink()
	const status = new Promise((resolve) => link.on('status', (s) => s.decks && resolve(s)))
	link.configure('127.0.0.1', desk.port, 'show-night-42')
	const fields = await status
	assert.equal(desk.heard[0], 'AUTH show-night-42', 'AUTH goes first')
	assert.equal(transportTitle(fields, link.authProblem), 'HELD')
	const ok = await new Promise((resolve) => link.send('TAKE 2', resolve))
	assert.equal(ok, true, 'OK AUTH did not stand in for the TAKE\'s answer')
	link.shutdown()
	await desk.stop()
})

test('without it the key says so, and a wrong one is not sent again', async () => {
	const desk = await lockedDesk('show-night-42')
	const link = new DeckboyLink()
	const needed = new Promise((resolve) => link.on('status', () => link.authProblem && resolve()))
	link.configure('127.0.0.1', desk.port)
	await needed
	assert.equal(link.authProblem, 'needed')
	assert.equal(transportTitle(link.status, link.authProblem), 'pass?')

	const refused = new Promise((resolve) => link.once('disconnected', resolve))
	link.configure('127.0.0.1', desk.port, 'wrong-one')
	await refused
	assert.equal(link.authProblem, 'refused')
	await new Promise((resolve) => setTimeout(resolve, 2500))   // past the reconnect delay
	assert.equal(desk.heard.filter((l) => l === 'AUTH wrong-one').length, 1,
		'a refused passphrase is not tried again by itself')
	link.shutdown()
	await desk.stop()
})

test('it comes back on its own after Deckboy restarts', async () => {
	const accepted = []
	const server = net.createServer((socket) => accepted.push(socket))
	await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
	const port = server.address().port

	const link = new DeckboyLink()
	link.configure('127.0.0.1', port)
	await new Promise((resolve) => link.once('connected', resolve))

	const reconnected = new Promise((resolve) => link.once('connected', resolve))
	const dropped = new Promise((resolve) => link.once('disconnected', resolve))
	link.socket.destroy()
	await dropped
	assert.equal(link.connected, false)
	// The retry is on a timer; an operator restarting Deckboy between shows
	// should not have to touch the deck.
	await reconnected
	assert.equal(link.connected, true)

	link.shutdown()
	// The server's own sockets have to go too: net.Server.close() waits for
	// live connections, and the reconnect test deliberately leaves one open.
	for (const s of accepted) s.destroy()
	await new Promise((resolve) => server.close(resolve))
})
