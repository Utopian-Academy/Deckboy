// plugin.js — the Stream Deck side.
//
// NO DEPENDENCIES. Stream Deck talks to a plugin over a plain WebSocket on
// localhost, and Node has had a WebSocket client built in since 22 — so this
// needs nothing from npm at all. For a plugin that runs on an operator's show
// machine that is worth having: nothing to audit, nothing to update, and
// nothing that can go missing between installing and opening the deck.
//
// Stream Deck launches us with -port, -pluginUUID, -registerEvent and -info,
// and expects the register event back on the socket before it will speak.

import { DeckboyLink, transportTitle } from './deckboy.js'

function parseArgs(argv) {
	const args = {}
	for (let i = 0; i < argv.length; i += 1) {
		const key = argv[i]
		if (key.startsWith('-') && i + 1 < argv.length) {
			args[key.slice(1)] = argv[i + 1]
			i += 1
		}
	}
	return args
}

const args = parseArgs(process.argv.slice(2))
const link = new DeckboyLink()

// Every visible key, so state changes can be pushed to all of them at once.
const contexts = new Map()

let ws = null

function toDeck(payload) {
	if (ws && ws.readyState === 1) ws.send(JSON.stringify(payload))
}

function setTitle(context, title) {
	toDeck({ event: 'setTitle', context, payload: { title, target: 0 } })
}

function showAlert(context) {
	toDeck({ event: 'showAlert', context })
}

function showOk(context) {
	toDeck({ event: 'showOk', context })
}

// What a key does when pressed. Everything is a Deckboy command line, which is
// the same vocabulary the manual documents and Companion drives -- one
// protocol, so a key does exactly what the same command does anywhere else.
function commandFor(action, settings) {
	switch (action) {
		case 'com.utopian-academy.deckboy.take': {
			const cue = (settings.cue || '').trim()
			return cue ? `TAKE ${cue}` : 'TAKE'
		}
		case 'com.utopian-academy.deckboy.stop':
			return 'STOP'
		case 'com.utopian-academy.deckboy.pause':
			return 'PAUSE'
		case 'com.utopian-academy.deckboy.panic':
			return 'PANIC'
		case 'com.utopian-academy.deckboy.blackout':
			return 'BLACKOUT TOGGLE'
		case 'com.utopian-academy.deckboy.command':
			return (settings.command || '').trim()
		default:
			return ''
	}
}

function refreshTitles() {
	const title = link.authProblem ? transportTitle(link.status, link.authProblem)
		: link.connected ? transportTitle(link.status) : 'offline'
	for (const [context, entry] of contexts) {
		// A key with its own words keeps them: someone who labelled a key
		// "HOUSE LIGHTS" did not ask for a transport readout on it.
		if (entry.settings && entry.settings.keepTitle) continue
		if (entry.action === 'com.utopian-academy.deckboy.take' ||
			entry.action === 'com.utopian-academy.deckboy.stop' ||
			entry.action === 'com.utopian-academy.deckboy.pause') {
			setTitle(context, title)
		} else if (link.authProblem) {
			setTitle(context, 'pass?')
		} else if (!link.connected) {
			setTitle(context, 'offline')
		} else {
			setTitle(context, '')
		}
	}
}

link.on('status', refreshTitles)
link.on('connected', refreshTitles)
link.on('disconnected', refreshTitles)

// Only a key that names a machine says where to connect. Stop, Pause, Panic
// and Blackout have no settings page, so their empty settings used to point
// the one shared connection back at this computer whenever one of them
// appeared after a Take key that named the show machine.
function configureFrom(settings) {
	const named = ['host', 'port', 'passphrase'].some((key) => String(settings[key] || '').trim())
	if (named || !link.socket) link.configure(settings.host, settings.port, settings.passphrase)
}

function connectToStreamDeck() {
	ws = new WebSocket(`ws://127.0.0.1:${args.port}`)

	ws.addEventListener('open', () => {
		ws.send(JSON.stringify({
			event: args.registerEvent,
			uuid: args.pluginUUID,
		}))
	})

	ws.addEventListener('message', (event) => {
		let msg
		try {
			msg = JSON.parse(event.data)
		} catch {
			return
		}
		const { event: name, context, action, payload } = msg
		const settings = (payload && payload.settings) || {}

		switch (name) {
			case 'willAppear':
				contexts.set(context, { action, settings })
				configureFrom(settings)
				refreshTitles()
				break
			case 'willDisappear':
				contexts.delete(context)
				break
			case 'didReceiveSettings': {
				const entry = contexts.get(context)
				if (entry) entry.settings = settings
				configureFrom(settings)
				break
			}
			case 'keyDown': {
				const command = commandFor(action, settings)
				if (!command) {
					showAlert(context)
					break
				}
				// The alert is the honest answer to a key that did nothing:
				// on a show machine, a button that looks like it worked and
				// did not is worse than one that says so. So the tick waits
				// for Deckboy's OK, and its ERR is an alert.
				if (!link.send(command, (ok) => (ok ? showOk(context) : showAlert(context)))) {
					showAlert(context)
				}
				break
			}
			default:
				break
		}
	})

	ws.addEventListener('close', () => {
		// Stream Deck closing the socket means Stream Deck is going away, and
		// so should we -- there is nothing left to control.
		link.shutdown()
		process.exit(0)
	})
}

if (args.port && args.registerEvent && args.pluginUUID) {
	connectToStreamDeck()
}
