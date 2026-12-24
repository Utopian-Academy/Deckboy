/*
 * Wiring tests.
 *
 * Companion itself isn't needed to catch the mistakes that actually happen in
 * a module: a preset referencing an action or feedback id that no longer
 * exists, button text using a variable that was never declared, or an option
 * missing the id its callback reads. Those fail silently at runtime — the
 * button just does nothing — so they are asserted here instead.
 *
 * The builders are driven with a stub instance, which also proves they don't
 * touch Companion internals at definition time.
 */

import assert from 'node:assert/strict'
import { test } from 'node:test'

import { buildActions } from '../src/actions.js'
import { buildFeedbacks } from '../src/feedbacks.js'
import { buildPresetSections, buildPresets } from '../src/presets.js'
import { buildVariableDefinitions } from '../src/variables.js'

function stubInstance() {
	const sent = []
	return {
		sent,
		state: { connected: true, global: { focus: '1' }, decks: new Map(), outputs: new Map() },
		sendCommand: (cmd) => sent.push(cmd),
		// No parseVariablesInString: base 2.x resolves option values before the
		// callback sees them, and removed the method. A stub that still offered
		// it would let a re-introduced call pass here and fail in Companion.
		log: () => {},
	}
}

const actions = buildActions(stubInstance())
const feedbacks = buildFeedbacks(stubInstance())
const presets = buildPresets()
const variableDefinitions = buildVariableDefinitions()
const variableIds = new Set(Object.keys(variableDefinitions))

test('every action has a callback and well-formed options', () => {
	for (const [id, action] of Object.entries(actions)) {
		assert.equal(typeof action.callback, 'function', `${id} callback`)
		assert.ok(action.name, `${id} needs a name`)
		for (const option of action.options ?? []) {
			assert.ok(option.id, `${id} has an option with no id`)
			assert.ok(option.type, `${id} option ${option.id} has no type`)
		}
	}
})

test('every feedback has a callback, a type and well-formed options', () => {
	for (const [id, feedback] of Object.entries(feedbacks)) {
		assert.equal(typeof feedback.callback, 'function', `${id} callback`)
		assert.ok(['boolean', 'advanced'].includes(feedback.type), `${id} type`)
		if (feedback.type === 'boolean') {
			assert.ok(feedback.defaultStyle, `${id} boolean feedback needs a defaultStyle`)
		}
		for (const option of feedback.options ?? []) {
			assert.ok(option.id, `${id} has an option with no id`)
		}
	}
})

test('presets only reference actions that exist', () => {
	for (const [presetId, preset] of Object.entries(presets)) {
		for (const step of preset.steps ?? []) {
			for (const action of [...(step.down ?? []), ...(step.up ?? [])]) {
				assert.ok(
					Object.hasOwn(actions, action.actionId),
					`preset "${presetId}" references unknown action "${action.actionId}"`,
				)
			}
		}
	}
})

test('presets only reference feedbacks that exist', () => {
	for (const [presetId, preset] of Object.entries(presets)) {
		for (const feedback of preset.feedbacks ?? []) {
			assert.ok(
				Object.hasOwn(feedbacks, feedback.feedbackId),
				`preset "${presetId}" references unknown feedback "${feedback.feedbackId}"`,
			)
		}
	}
})

test('variable definitions are keyed by id, as base 2.x expects', () => {
	assert.ok(!Array.isArray(variableDefinitions), 'definitions must be an object, not an array')
	for (const [variableId, definition] of Object.entries(variableDefinitions)) {
		assert.ok(variableId.length > 0, 'a variable has an empty id')
		assert.ok(definition?.name, `variable "${variableId}" needs a name`)
		assert.ok(
			!Object.hasOwn(definition, 'variableId'),
			`variable "${variableId}" still carries the 1.x variableId field`,
		)
	}
})

test('presets use the 2.x simple type and carry no category', () => {
	for (const [presetId, preset] of Object.entries(presets)) {
		assert.equal(preset.type, 'simple', `preset "${presetId}" must be type simple`)
		assert.ok(
			!Object.hasOwn(preset, 'category'),
			`preset "${presetId}" still carries a 1.x category; sections replace it`,
		)
	}
})

test('every preset appears in exactly one section, and every section entry exists', () => {
	const sections = buildPresetSections()
	const seen = new Map()
	for (const section of sections) {
		assert.ok(section.id, 'a section has no id')
		assert.ok(section.name, `section "${section.id}" has no name`)
		for (const presetId of section.definitions) {
			assert.ok(Object.hasOwn(presets, presetId), `section "${section.id}" lists unknown preset "${presetId}"`)
			assert.ok(!seen.has(presetId), `preset "${presetId}" is listed in two sections`)
			seen.set(presetId, section.id)
		}
	}
	for (const presetId of Object.keys(presets)) {
		// A preset missing from the structure is defined but unreachable: it
		// simply never appears in Companion's preset browser.
		assert.ok(seen.has(presetId), `preset "${presetId}" is in no section and would be invisible`)
	}
})

test('preset option keys match the definition they target', () => {
	for (const [presetId, preset] of Object.entries(presets)) {
		for (const step of preset.steps ?? []) {
			for (const used of step.down ?? []) {
				const known = new Set((actions[used.actionId].options ?? []).map((o) => o.id))
				for (const key of Object.keys(used.options ?? {})) {
					assert.ok(known.has(key), `preset "${presetId}" sets unknown action option "${key}"`)
				}
			}
		}
		for (const used of preset.feedbacks ?? []) {
			const known = new Set((feedbacks[used.feedbackId].options ?? []).map((o) => o.id))
			for (const key of Object.keys(used.options ?? {})) {
				assert.ok(known.has(key), `preset "${presetId}" sets unknown feedback option "${key}"`)
			}
		}
	}
})

test('every $(deckboy:...) in preset text is a declared variable', () => {
	for (const [presetId, preset] of Object.entries(presets)) {
		const text = preset.style?.text ?? ''
		for (const match of text.matchAll(/\$\(deckboy:([a-zA-Z0-9_]+)\)/g)) {
			assert.ok(variableIds.has(match[1]), `preset "${presetId}" uses undeclared variable "${match[1]}"`)
		}
	}
})

test('actions emit the expected Deckboy commands', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.take.callback({ options: { deck: 0 } })
	assert.deepEqual(self.sent, ['TAKE'], 'deck 0 must not emit a DECK prefix')

	self.sent.length = 0
	await built.take.callback({ options: { deck: 2 } })
	assert.deepEqual(self.sent, ['DECK 2 TAKE', 'DECK 1'], 'a named deck acts there, then focus goes back')

	self.sent.length = 0
	await built.take.callback({ options: { deck: 1 } })
	assert.deepEqual(self.sent, ['DECK 1 TAKE'], 'no restore needed when the deck already has focus')

	self.sent.length = 0
	await built.take_cue.callback({ options: { deck: 0, cue: '7' } })
	assert.deepEqual(self.sent, ['TAKE 7'])

	self.sent.length = 0
	await built.seek.callback({ options: { deck: 0, mode: 'abs', seconds: '30' } })
	assert.deepEqual(self.sent, ['SEEKPOS 30'])

	self.sent.length = 0
	await built.custom.callback({ options: { command: '  PANIC  ' } })
	assert.deepEqual(self.sent, ['PANIC'], 'custom commands are trimmed')

	self.sent.length = 0
	await built.custom.callback({ options: { command: '   ' } })
	assert.deepEqual(self.sent, [], 'an empty custom command sends nothing')

	self.sent.length = 0
	await built.take_all.callback({ options: {} })
	await built.dash_tile.callback({ options: { tile: 3 } })
	await built.sequence.callback({ options: { steps: ' DECK 1 TAKE 1 ; WAIT 2 ' } })
	await built.sequence.callback({ options: { steps: '   ' } })
	await built.sequence_stop.callback({ options: {} })
	assert.deepEqual(
		self.sent,
		['ALLTAKE', 'DASH 3', 'SEQ DECK 1 TAKE 1 ; WAIT 2', 'SEQ STOP'],
		'show-wide actions; an empty sequence sends nothing',
	)
})

test('audio routing actions emit the expected commands', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.patch_point.callback({ options: { deck: 2, output: ' PRESS FEED ', send: 'level', db: -6 } })
	await built.patch_point.callback({ options: { deck: 0, output: 'FOH', send: 'off', db: 0 } })
	await built.patch_point.callback({ options: { deck: 3, output: 'SUB', send: 'level', db: 20 } })
	await built.patch_point.callback({ options: { deck: 1, output: '  ', send: 'level', db: 0 } })
	await built.limiter.callback({ options: { state: 'on', device: '' } })
	await built.limiter.callback({ options: { state: 'off', device: 'Speakers (USB)' } })
	await built.output_fx_bypass.callback({ options: { state: 'on', device: '' } })
	await built.output_fx_bypass.callback({ options: {} })
	assert.deepEqual(
		self.sent,
		[
			'PATCH 2 PRESS FEED -6',
			'PATCH 1 FOH OFF',
			'PATCH 3 SUB 6',
			'LIMITER ON',
			'LIMITER OFF DEVICE Speakers (USB)',
			'OUTPUTFX BYPASS ON',
			'OUTPUTFX BYPASS ON',
		],
		'deck 0 names the focused deck, a level is held to -48..+6, an empty name sends nothing',
	)

	const unfocused = stubInstance()
	unfocused.state.global = {}
	await buildActions(unfocused).patch_point.callback({ options: { deck: 0, output: 'FOH', send: 'off' } })
	assert.deepEqual(unfocused.sent, [], 'with no focused deck known, PATCH sends nothing')
})

test('VJ actions emit the expected commands', async () => {
	const self = stubInstance()
	const built = buildActions(self)

	// A bare VJ reports STATUS rather than toggling, so a toggle button needs a
	// verb of its own -- otherwise the surface has to know which state the app
	// is in before it can pick between ON and OFF, which is the thing the
	// surface exists to save you.
	await built.vj_mode.callback({ options: { state: 'toggle' } })
	assert.deepEqual(self.sent, ['VJ TOGGLE'])

	self.sent.length = 0
	await built.vj_mode.callback({ options: { state: 'on' } })
	assert.deepEqual(self.sent, ['VJ ON'])

	self.sent.length = 0
	await built.vj_mix.callback({ options: { value: 0.35 } })
	assert.deepEqual(self.sent, ['VJ MIX 0.35'])

	self.sent.length = 0
	await built.vj_blend.callback({ options: { blend: 'multiply' } })
	assert.deepEqual(self.sent, ['VJ BLEND multiply'])

	self.sent.length = 0
	await built.vj_tap.callback({ options: {} })
	await built.vj_bpm.callback({ options: { value: 124 } })
	await built.vj_quantise.callback({ options: { state: 'on' } })
	await built.vj_decks.callback({ options: { a: 1, b: 3 } })
	assert.deepEqual(self.sent, ['VJ TAP', 'VJ BPM 124', 'VJ QUANTISE ON', 'VJ DECKS 1 3'])
})

test('audio effect actions emit the expected commands', async () => {
	const self = stubInstance()
	const built = buildActions(self)

	await built.audiofx_add.callback({ options: { effect: 'comp', amount: 80 } })
	assert.deepEqual(self.sent, ['AUDIOFX ADD comp 80'], 'add names the effect and a percent')

	self.sent.length = 0
	await built.audiofx_amount.callback({ options: { index: 2, value: 45 } })
	assert.deepEqual(self.sent, ['AUDIOFX 2 45'], 'the slot is 1-based, as the read-back prints it')

	self.sent.length = 0
	await built.audiofx_bypass.callback({ options: { index: 3, state: 'on' } })
	assert.deepEqual(self.sent, ['AUDIOFX 3 BYPASS ON'])

	self.sent.length = 0
	await built.audiofx_remove.callback({ options: { index: 1 } })
	assert.deepEqual(self.sent, ['AUDIOFX 1 OFF'])

	self.sent.length = 0
	await built.audiofx_clear.callback({ options: {} })
	assert.deepEqual(self.sent, ['AUDIOFX CLEAR'])
})

test('effect actions emit the expected commands', async () => {
	const self = stubInstance()
	const built = buildActions(self)

	await built.fx_add.callback({ options: { effect: ' schlieren ', amount: 0.9 } })
	assert.deepEqual(self.sent, ['FX ADD schlieren 0.9'], 'the effect name is trimmed')

	self.sent.length = 0
	await built.fx_add.callback({ options: { effect: '   ', amount: 1 } })
	assert.deepEqual(self.sent, [], 'no effect name sends nothing')

	self.sent.length = 0
	await built.fx_amount.callback({ options: { index: 2, value: 0.4 } })
	await built.fx_param.callback({ options: { index: 1, slot: 'C', value: 0.7 } })
	assert.deepEqual(self.sent, ['FX AMOUNT 2 0.4', 'FX PARAM 1 C 0.7'])

	// on/off carry no value, and must not emit a trailing space -- the parser
	// splits on whitespace and an empty final token is not the same as none.
	self.sent.length = 0
	await built.fx_lfo.callback({ options: { index: 1, slot: 'A', what: 'on', value: '' } })
	assert.deepEqual(self.sent, ['FX LFO 1 A on'])

	self.sent.length = 0
	await built.fx_lfo.callback({ options: { index: 1, slot: 'E', what: 'beats', value: '4' } })
	assert.deepEqual(self.sent, ['FX LFO 1 E beats 4'])
	self.sent.length = 0
	await built.fx_lfo.callback({ options: { index: 2, slot: 'G', what: 'on', value: '' } })
	assert.deepEqual(self.sent, ['FX LFO 2 G on'], 'the sixth parameter has an LFO too')
	self.sent.length = 0
	await built.fx_param.callback({ options: { index: 1, slot: 'F', value: 0.25 } })
	assert.deepEqual(self.sent, ['FX PARAM 1 F 0.25'], 'parameters run A to F')
	self.sent.length = 0
	await built.fx_choice.callback({ options: { index: 3, slot: 'B', value: ' whole picture ' } })
	assert.deepEqual(self.sent, ['FX CHOICE 3 B whole picture'], 'a choice by name, trimmed')
	self.sent.length = 0
	await built.fx_choice.callback({ options: { index: 3, slot: 'A', value: '' } })
	assert.deepEqual(self.sent, [], 'an empty choice sends nothing')

	self.sent.length = 0
	await built.fx_clear.callback({ options: {} })
	await built.fx_copy_paste.callback({ options: { action: 'paste' } })
	assert.deepEqual(self.sent, ['FX CLEAR', 'FX PASTE'])

	self.sent.length = 0
	await built.code_set.callback({ options: { expression: ' r, y, 0.5 ' } })
	assert.deepEqual(self.sent, ['CODE SET r, y, 0.5'])
})

test('feedbacks read the polled state', async () => {
	const self = stubInstance()
	const built = buildFeedbacks(self)
	self.state.decks.set(1, { status: 'Playing', active: '3', selected: '4', pos: '00:10.0', dur: '00:15.0' })
	self.state.outputs.set(1, { enabled: 'on', health: 'live' })

	assert.equal(built.deck_status.callback({ options: { deck: 1, status: 'Playing' } }), true)
	assert.equal(built.deck_status.callback({ options: { deck: 1, status: 'Paused' } }), false)
	// deck 0 resolves through global focus
	assert.equal(built.deck_status.callback({ options: { deck: 0, status: 'Playing' } }), true)
	assert.equal(await built.cue_is_live.callback({ options: { deck: 1, cue: '3' } }), true)
	assert.equal(await built.cue_is_live.callback({ options: { deck: 1, cue: '4' } }), false)
	assert.equal(await built.cue_is_selected.callback({ options: { deck: 1, cue: '4' } }), true)
	assert.equal(built.deck_remaining_below.callback({ options: { deck: 1, seconds: 10 } }), true)
	assert.equal(built.deck_remaining_below.callback({ options: { deck: 1, seconds: 3 } }), false)
	assert.equal(built.output_enabled.callback({ options: { output: 1 } }), true)
	assert.equal(built.output_health.callback({ options: { output: 1, health: 'live' } }), true)
	assert.equal(built.connection_lost.callback({ options: {} }), false)
})

/*
 * The three changes requested on the v1.0.1 review. Each of these fails
 * silently in the field -- an empty variable, a surface that stops updating, a
 * second command nobody typed -- so each is asserted rather than trusted.
 */

test('every deck and output the options offer has variables behind it', () => {
	// The options used to offer 1-16 while variables were built for four, so a
	// button on deck 7 drove a real playlist and every variable about it was
	// empty. Read the ranges out of the built options rather than restating
	// them, so this fails if they drift apart again.
	const maxOf = (defs, label) => {
		let seen = 0
		for (const def of Object.values(defs)) {
			for (const opt of def.options ?? []) {
				if (String(opt.label ?? '').startsWith(label) && Number.isFinite(opt.max)) {
					seen = Math.max(seen, opt.max)
				}
			}
		}
		return seen
	}
	const deckMax = Math.max(maxOf(actions, 'Deck'), maxOf(feedbacks, 'Deck'))
	const outputMax = Math.max(maxOf(actions, 'Output'), maxOf(feedbacks, 'Output'))
	assert.ok(deckMax > 0, 'no deck option found to check')
	for (let d = 1; d <= deckMax; d++) {
		assert.ok(variableIds.has(`deck${d}_cue`), `deck ${d} is selectable but has no variables`)
	}
	for (let o = 1; o <= outputMax; o++) {
		assert.ok(variableIds.has(`output${o}_enabled`), `output ${o} is selectable but has no variables`)
	}
})

test('a newline in an option cannot smuggle a second command', async () => {
	// The protocol is newline-delimited, and option values have their variables
	// resolved before the callback sees them. A value carrying a newline used to
	// become two commands in one send -- the second of which could be anything.
	const { default: DeckboyInstance } = await import('../src/main.js')
	const sends = []
	const instance = Object.create(DeckboyInstance.prototype)
	instance.socket = { isConnected: true, send: (s) => sends.push(s) }
	instance.log = () => {}

	instance.sendCommand('GOTO My Cue\nBLACKOUT')
	assert.equal(sends.length, 1, 'one press must be one send')
	assert.equal(sends[0].match(/\n/g).length, 1, 'exactly one newline, at the end')
	assert.ok(!/\nBLACKOUT/.test(sends[0]), 'the smuggled command must not survive')

	sends.length = 0
	instance.sendCommand('SELECT 3\r\nPANIC')
	assert.equal(sends.length, 1)
	assert.ok(!/PANIC\n/.test(sends[0].replace(/ PANIC/, '')), 'CRLF must not split either')
})

test('a STATUS that never answers does not stop polling', async () => {
	// statusPending was cleared in exactly one place, after a reply carrying a
	// DECKBOY line. A reply that never arrived left it true for the life of the
	// connection and the surface quietly stopped updating.
	const { default: DeckboyInstance } = await import('../src/main.js')
	const sends = []
	const instance = Object.create(DeckboyInstance.prototype)
	instance.socket = { isConnected: true, send: (s) => sends.push(s) }
	instance.log = () => {}
	instance.config = { pollInterval: 250 }
	instance.statusPending = false
	instance.statusSentAt = 0

	instance.requestStatus()
	assert.equal(sends.length, 1, 'the first poll goes out')
	instance.requestStatus()
	assert.equal(sends.length, 1, 'a second is held while one is outstanding')

	// Nothing ever answers. Wind the clock past the stall window.
	instance.statusSentAt = Date.now() - (instance.statusStallMs() + 50)
	instance.requestStatus()
	assert.equal(sends.length, 2, 'a stalled request is abandoned and polling resumes')
})

test('an acknowledgement does not end an outstanding STATUS', async () => {
	// The OK for a button press used to clear statusPending, so a second STATUS
	// went out while the first was still on its way. Only a real report -- or
	// the stall timeout -- ends the request.
	const instance = await bareInstance()
	instance.statusPending = true
	instance.handleData(Buffer.from('OK TAKE\n'))
	assert.equal(instance.statusPending, true)
})

async function bareInstance() {
	const { default: DeckboyInstance } = await import('../src/main.js')
	const instance = Object.create(DeckboyInstance.prototype)
	instance.log = () => {}
	// A full report sets the connection OK (flushReport); the real updateStatus
	// needs Companion behind it.
	instance.updateStatus = () => {}
	instance.receiveBuffer = ''
	instance.state = { connected: true, global: {}, decks: new Map(), outputs: new Map() }
	instance.published = []
	instance.setVariableValues = (values) => instance.published.push(values)
	instance.checkAllFeedbacks = () => {}
	return instance
}

const REPORT =
	'DECKBOY_0.01 focus=1 decks=2 outputs=1 master_vol=100\n' +
	'DECK 1 name="Deck 1" status=Playing active=3 cue="Opener" pos=00:01.0 dur=00:10.0\n' +
	'DECK 2 name="Deck 2" status=Stopped active=0 cue="" pos=00:00.0 dur=00:00.0\n' +
	'OUTPUT 1 name="Output 1" enabled=on health=live\n'

test('a STATUS reply split across TCP chunks is published whole', async () => {
	// Flushing at the end of every chunk published the first half of a split
	// reply and dropped the rest. The header says how many lines follow.
	const instance = await bareInstance()
	const bytes = Buffer.from(REPORT)
	for (let cut = 1; cut < bytes.length; cut += 7) {
		instance.state.decks = new Map()
		instance.state.outputs = new Map()
		instance.statusPending = true
		instance.handleData(bytes.subarray(0, cut))
		instance.handleData(bytes.subarray(cut))
		assert.equal(instance.state.decks.size, 2, `cut at ${cut}: both decks`)
		assert.equal(instance.state.outputs.size, 1, `cut at ${cut}: the output`)
		assert.equal(instance.statusPending, false, `cut at ${cut}: request ended`)
	}
})

test('a non-ASCII cue name split mid-character survives', async () => {
	const instance = await bareInstance()
	const bytes = Buffer.from(REPORT.replace('Opener', 'Ouverture é'))
	const at = bytes.indexOf(Buffer.from('é')) + 1
	instance.handleData(bytes.subarray(0, at))
	instance.handleData(bytes.subarray(at))
	assert.equal(instance.state.decks.get(1).cue, 'Ouverture é')
})

test('a peer that never sends a newline cannot grow the buffer without limit', async () => {
	const instance = await bareInstance()
	instance.handleData(Buffer.alloc(70 * 1024, 0x41))
	assert.equal(instance.receiveBuffer, '')
})

test('a link that stops answering is marked failed and reconnected', async () => {
	// A pulled cable raises no error for minutes; the buttons kept showing the
	// last tally as if all was well.
	const instance = await bareInstance()
	instance.config = { pollInterval: 250 }
	instance.socket = { isConnected: true, send: () => {} }
	let reconnects = 0
	const statuses = []
	instance.openConnection = () => reconnects++
	instance.updateStatus = (status) => statuses.push(status)
	instance.statusPending = false
	instance.requestStatus()
	for (let i = 0; i < 3; i++) {
		instance.statusSentAt = Date.now() - (instance.statusStallMs() + 50)
		instance.requestStatus()
	}
	assert.equal(reconnects, 1)
	assert.equal(statuses.at(-1), 'connection_failure')
})

test('polling sends nothing while disconnected', async () => {
	const instance = await bareInstance()
	const sends = []
	instance.config = { pollInterval: 250 }
	const logs = []
	instance.log = (level, text) => logs.push(`${level} ${text}`)
	instance.socket = { isConnected: false, send: (s) => sends.push(s) }
	for (let i = 0; i < 5; i++) instance.requestStatus()
	assert.deepEqual(sends, [])
	assert.deepEqual(logs, [], 'a closed Deckboy must not fill the log, one line per poll')
})

test('only changed variables are republished', async () => {
	const instance = await bareInstance()
	instance.handleData(Buffer.from(REPORT))
	const first = Object.keys(instance.published.at(-1)).length
	instance.handleData(Buffer.from(REPORT.replace('pos=00:01.0', 'pos=00:02.0')))
	const second = instance.published.at(-1)
	assert.ok(first > 10)
	assert.ok(Object.keys(second).length < 5, 'a moving playhead changes a handful of values')
	const count = instance.published.length
	instance.handleData(Buffer.from(REPORT.replace('pos=00:01.0', 'pos=00:02.0')))
	assert.equal(instance.published.length, count, 'an identical report publishes nothing')
})

test('a cue number that is empty or not a position sends nothing', async () => {
	// SELECT with nothing after it was refused, and the TAKE that followed put
	// whatever was selected on air.
	const self = stubInstance()
	const built = buildActions(self)
	for (const cue of ['', '  ', 'abc', '0', '-2', '1.5', undefined]) {
		await built.take_cue.callback({ options: { deck: 0, cue } })
		await built.select_cue.callback({ options: { deck: 0, cue } })
	}
	assert.deepEqual(self.sent, [])
})

test('number options that are not numbers send nothing', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.master_volume.callback({ options: { value: undefined } })
	await built.master_dimmer.callback({ options: { value: 'abc' } })
	await built.audiofx_remove.callback({ options: { index: '' } })
	await built.take.callback({ options: { deck: 'x' } })
	assert.deepEqual(self.sent, [])
	await built.audiofx_remove.callback({ options: { index: 2.6 } })
	assert.deepEqual(self.sent, ['AUDIOFX 3 OFF'], 'an index is sent as a whole number')
})

test('an option saved before it existed does not throw', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.vj_mode.callback({ options: {} })
	await built.fx_copy_paste.callback({ options: {} })
	assert.deepEqual(self.sent, ['VJ TOGGLE', 'FX COPY'])
})

test('every index-style number option is integer-only', () => {
	for (const defs of [actions, feedbacks]) {
		for (const [id, def] of Object.entries(defs)) {
			for (const opt of def.options ?? []) {
				if (opt.type !== 'number') continue
				if (['deck', 'output', 'display', 'index', 'a', 'b'].includes(opt.id)) {
					assert.equal(opt.asInteger, true, `${id}.${opt.id} needs asInteger`)
				}
			}
		}
	}
})

test('fixed-choice dropdown ids are lower case', () => {
	for (const [id, def] of Object.entries(actions)) {
		for (const opt of def.options ?? []) {
			if (opt.type !== 'dropdown' || opt.id === 'slot') continue
			for (const c of opt.choices) assert.equal(c.id, String(c.id).toLowerCase(), `${id}.${opt.id} ${c.id}`)
		}
	}
})

/*
 * The items from the v1.0.4 review.
 */

test('every dropdown opts out of auto-expression', () => {
	for (const defs of [actions, feedbacks]) {
		for (const [id, def] of Object.entries(defs)) {
			for (const opt of def.options ?? []) {
				if (opt.type === 'dropdown') assert.equal(opt.disableAutoExpression, true, `${id}.${opt.id}`)
			}
		}
	}
})

test('a blank seek sends nothing; a signed one is relative', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	for (const seconds of ['', '  ', undefined, 'abc']) {
		await built.seek.callback({ options: { deck: 0, mode: 'rel', seconds } })
		await built.seek.callback({ options: { deck: 0, mode: 'abs', seconds } })
	}
	assert.deepEqual(self.sent, [])
	await built.seek.callback({ options: { deck: 0, mode: 'rel', seconds: ' +10 ' } })
	assert.deepEqual(self.sent, ['SEEK +10'])
})

test('a relative seek is always signed, so the desk never reads it as a time', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.seek.callback({ options: { deck: 0, mode: 'rel', seconds: '10' } })
	await built.seek.callback({ options: { deck: 0, mode: 'rel', seconds: '-5' } })
	await built.seek.callback({ options: { deck: 0, mode: 'abs', seconds: '30' } })
	assert.deepEqual(self.sent, ['SEEK +10', 'SEEK -5', 'SEEKPOS 30'])
})

test('a blank cue number is never live or selected', () => {
	const self = stubInstance()
	const built = buildFeedbacks(self)
	self.state.decks.set(1, { status: 'Stopped', active: '', selected: '' })
	for (const cue of ['', '  ', undefined]) {
		assert.equal(built.cue_is_live.callback({ options: { deck: 1, cue } }), false)
		assert.equal(built.cue_is_selected.callback({ options: { deck: 1, cue } }), false)
	}
})

test('a moving playhead re-checks only the time-remaining feedback', async () => {
	const instance = await bareInstance()
	let all = 0
	const some = []
	instance.checkAllFeedbacks = () => all++
	instance.checkFeedbacks = (...ids) => some.push(...ids)
	instance.handleData(Buffer.from(REPORT))
	assert.equal(all, 1)
	instance.handleData(Buffer.from(REPORT.replace('pos=00:01.0', 'pos=00:02.0')))
	assert.equal(all, 1, 'the playhead alone does not re-check every feedback')
	assert.deepEqual(some, ['deck_remaining_below'])
	instance.handleData(Buffer.from(REPORT.replace('status=Playing', 'status=Paused')))
	assert.equal(all, 2)
})

test('effect colour sends FX COLOUR as hex', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	await built.fx_colour.callback({ options: { index: 2, slot: 'own', colour: 0xff2040 } })
	await built.fx_colour.callback({ options: { index: 1, slot: 'c', colour: 0x0000ff } })
	await built.fx_colour.callback({ options: { index: 1, slot: 'a', colour: 0x00ff } })
	assert.deepEqual(self.sent, ['FX COLOUR 2 #ff2040', 'FX COLOUR 1 C #0000ff', 'FX COLOUR 1 A #0000ff'])
	self.sent.length = 0
	for (const colour of [undefined, '', 'red']) {
		await built.fx_colour.callback({ options: { index: 1, slot: 'own', colour } })
	}
	await built.fx_colour.callback({ options: { index: '', slot: 'own', colour: 0xff0000 } })
	assert.deepEqual(self.sent, [], 'no colour, or no effect number, sends nothing')
})

test('the 0.99.428 actions send the commands the app documents', async () => {
	const self = stubInstance()
	const built = buildActions(self)
	const run = (id, options) => built[id].callback({ options })
	await run('direction', { deck: 0, direction: 'reverse' })
	await run('datamosh', { deck: 0 })
	await run('vj_link', { state: 'on' })
	await run('vj_quantise', { state: '2' })
	await run('shader_load', { path: 'C:/shaders/a.fs' })
	await run('shader_set', { input: 'speed', value: '0.5' })
	await run('shader_lfo', { input: 'speed', what: 'rate', value: '2' })
	await run('lumia_set', { control: 'palette', value: 'ice' })
	await run('lumia_lfo', { control: 'flow', what: 'on', value: '' })
	await run('illusion_set', { control: 'shape', value: 'cafe' })
	await run('illusion_lfo', { control: 'speed', what: 'rate', value: '0.5' })
	await run('voice_say', { text: 'Hello there' })
	await run('voice_character', { name: 'CUSTOM' })
	await run('voice_mode', { mode: 'sounds' })
	await run('voice_shape', { what: 'pitch', value: 120 })
	await run('captions_live', { state: 'on' })
	await run('captions_source', { source: 'deck', number: 2 })
	await run('captions_show', { output: 1, state: 'off' })
	await run('captions_layout', { what: 'size', value: 120 })
	await run('subtitles', { state: 'toggle' })
	await run('pad_set', { deck: 1, x: 0.25, y: 0.75 })
	await run('pad_release', { deck: 1 })
	await run('pad_mode', { deck: 1, mode: 'latch' })
	await run('pad_assign', { deck: 1, slot: 1, x: 'OPACITY', y: 'FX1.AMOUNT' })
	await run('pad_slot', { deck: 1, slot: 1, what: 'off' })
	await run('pad_slot', { deck: 1, slot: 1, what: 'remove' })
	await run('render_control', { what: 'cancel' })
	await run('blend_row', { first: 1, count: 3, overlap: 200 })
	assert.deepEqual(self.sent, [
		'DIRECTION REVERSE',
		'DATAMOSH',
		'VJ LINK ON',
		'VJ QUANTISE 2',
		'SHADER LOAD C:/shaders/a.fs',
		'SHADER SET speed 0.5',
		'SHADER LFO speed RATE 2',
		'LUMIA PALETTE ice',
		'LUMIA LFO FLOW ON',
		'ILLUSION SHAPE cafe',
		'ILLUSION LFO SPEED RATE 0.5',
		'VOICE SAY Hello there',
		'VOICE CHARACTER CUSTOM',
		'VOICE MODE SOUNDS',
		'VOICE PITCH 120',
		'CAPTIONS LIVE ON',
		'CAPTIONS SOURCE DECK 2',
		'CAPTIONS SHOW 1 OFF',
		'CAPTIONS SIZE 120',
		'SUBTITLE TOGGLE',
		'PAD 1 SET 0.25 0.75',
		'PAD 1 RELEASE',
		'PAD 1 MODE LATCH',
		'PAD 1 ASSIGN 1 OPACITY FX1.AMOUNT',
		'PAD 1 CHIP 1 OFF',
		'PAD 1 REMOVE 1',
		'RENDER CANCEL',
		'VIDEO BLEND ROW 1 3 200',
	])
})

test('Output no screen sends what Deckboy 0.99.435 answers', async () => {
	const inst = stubInstance()
	const acts = buildActions(inst)
	await acts.output_no_screen.callback({ options: { output: 2, mode: 'none', size: '1920x1080', rate: '50' } })
	await acts.output_no_screen.callback({ options: { output: 2, mode: 'none', size: 'keep', rate: 'keep' } })
	await acts.output_no_screen.callback({ options: { output: 2, mode: 'screen', display: 1 } })
	assert.deepEqual(inst.sent, [
		'OUTPUT SELECT 2',
		'DISPLAY NONE 1920x1080 50',
		'OUTPUT SELECT 2',
		'DISPLAY NONE',
		'OUTPUT SELECT 2',
		'DISPLAY 1',
	])
})

test('A/V Sync actions send what Deckboy 0.99.434 answers', async () => {
	const inst = stubInstance()
	const acts = buildActions(inst)
	await acts.avsync_card.callback({ options: {} })
	await acts.avsync_screen.callback({ options: { state: 'show' } })
	await acts.avsync_screen.callback({ options: { state: 'hide' } })
	await acts.avsync_measure.callback({ options: { mode: 'reset' } })
	await acts.avsync_measure.callback({ options: { mode: 'on' } })
	assert.deepEqual(inst.sent, [
		'PATTERN ADD av-sync',
		'SCOPES SCOPES',
		'SCOPES BIG avsync',
		'SCOPES BIG off',
		'SCOPES PROGRAM',
		'SCOPES AVSYNC RESET',
		'SCOPES AVSYNC ON',
	])
})

test('Sutekh Time Tunneller and Swirl actions send what Deckboy 0.99.436 answers', async () => {
	const inst = stubInstance()
	const acts = buildActions(inst)
	await acts.sutekh_add.callback({ options: {} })
	await acts.sutekh_machine.callback({ options: { which: 'machine', machine: '13' } })
	await acts.sutekh_machine.callback({ options: { which: 'from', machine: '1' } })
	await acts.sutekh_machine.callback({ options: { which: 'to', machine: '29' } })
	await acts.sutekh_set.callback({ options: { control: 'travel', value: '60' } })
	await acts.sutekh_set.callback({ options: { control: 'bright', value: ' 42.5 ' } })
	await acts.sutekh_bounce.callback({ options: { state: 'off' } })
	await acts.sutekh_detail.callback({ options: { detail: 'fine' } })
	await acts.sutekh_lfo.callback({ options: { control: 'machine', what: 'on', value: '' } })
	await acts.sutekh_lfo.callback({ options: { control: 'colour', what: 'rate', value: '0.25' } })
	await acts.swirl_mode.callback({ options: { mode: '2' } })
	await acts.swirl_palette.callback({ options: { palette: '3' } })
	await acts.swirl_set.callback({ options: { control: 'speed', value: '-1.5' } })
	await acts.swirl_set.callback({ options: { control: 'bands', value: '6' } })
	assert.deepEqual(inst.sent, [
		'PATTERN ADD sutekh',
		'SUTEKH MACHINE 13',
		'SUTEKH FROM 1',
		'SUTEKH TO 29',
		'SUTEKH TRAVEL 60',
		'SUTEKH BRIGHT 42.5',
		'SUTEKH BOUNCE OFF',
		'SUTEKH DETAIL FINE',
		'SUTEKH LFO MACHINE ON',
		'SUTEKH LFO COLOUR RATE 0.25',
		'SWIRL MODE 2',
		'SWIRL PALETTE 3',
		'SWIRL SPEED -1.5',
		'SWIRL BANDS 6',
	])
})

test('Sutekh machine controls send what Deckboy 0.99.437 answers, and nothing it would refuse', async () => {
	const inst = stubInstance()
	const acts = buildActions(inst)
	await acts.sutekh_machine_set.callback({ options: { machine: '11', control: 'line count', value: '70' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '29', control: ' feedback  zoom ', value: '12.5' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '14', control: 'mirror left/right', value: '0' } })
	await acts.sutekh_machine_reset.callback({ options: { machine: '6' } })
	await acts.sutekh_machine_reset.callback({ options: { machine: 'all' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '30', control: 'glow', value: '50' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '1', control: 'glow', value: '101' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '1', control: '', value: '50' } })
	await acts.sutekh_machine_set.callback({ options: { machine: '1', control: 'glow; STOP', value: '50' } })
	assert.deepEqual(inst.sent, [
		'SUTEKH SET 11 line count 70',
		'SUTEKH SET 29 feedback zoom 12.5',
		'SUTEKH SET 14 mirror left/right 0',
		'SUTEKH RESET 6',
		'SUTEKH RESET ALL',
	])
})

test('Sutekh and Swirl send nothing for a value Deckboy would refuse', async () => {
	const inst = stubInstance()
	const acts = buildActions(inst)
	await acts.sutekh_set.callback({ options: { control: 'travel', value: '' } })
	await acts.sutekh_set.callback({ options: { control: 'travel', value: '101' } })
	await acts.sutekh_set.callback({ options: { control: 'glide', value: 'fast' } })
	await acts.sutekh_machine.callback({ options: { which: 'machine', machine: '30' } })
	await acts.swirl_set.callback({ options: { control: 'bands', value: '2.5' } })
	await acts.swirl_set.callback({ options: { control: 'zoom', value: '5' } })
	await acts.swirl_set.callback({ options: { control: 'pixels', value: '' } })
	await acts.swirl_mode.callback({ options: { mode: '4' } })
	assert.deepEqual(inst.sent, [], 'a refused value is not sent')
})

// ── The version after 0.99.437: DJ decks, turntables, scores, the mixer ────

async function press(id, options, state = {}) {
	const self = stubInstance()
	Object.assign(self.state, state)
	await buildActions(self)[id].callback({ options })
	return self.sent
}

test('DJ EQ: a kill button brings a killed band back, on its own deck', async () => {
	assert.deepEqual(await press('deck_eq', { deck: 0, band: 'low', what: 'toggle' }), ['DECKEQ LOW KILL'])
	const killed = { decks: new Map([[2, { eq_low: 'kill', eq_high: '0' }]]) }
	assert.deepEqual(await press('deck_eq', { deck: 2, band: 'low', what: 'toggle' }, killed), [
		'DECK 2 DECKEQ LOW 0',
		'DECK 1',
	])
	assert.deepEqual(await press('deck_eq', { deck: 2, band: 'high', what: 'toggle' }, killed), [
		'DECK 2 DECKEQ HIGH KILL',
		'DECK 1',
	])
	assert.deepEqual(await press('deck_eq', { deck: 0, band: 'mid', what: 'level', db: 9 }), ['DECKEQ MID 6'])
})

test('turntable: named by number, so focus never moves', async () => {
	assert.deepEqual(await press('turntable', { deck: 2, what: 'hold' }), ['TURNTABLE 2 HOLD'])
	assert.deepEqual(await press('turntable', { deck: 0, what: 'release' }), ['TURNTABLE RELEASE'])
	assert.deepEqual(await press('turntable', { deck: 1, what: 'needle_on' }), ['TURNTABLE 1 NEEDLE ON'])
	assert.deepEqual(await press('turntable_nudge', { deck: 1, turns: -0.02 }), ['TURNTABLE 1 NUDGE -0.02'])
	assert.deepEqual(await press('turntable_look', { deck: 1, pressing: 'cherry' }), ['TURNTABLE 1 PRESSING cherry'])
	const hold = presets.dj_hold_1.steps[0]
	assert.equal(hold.down[0].options.what, 'hold')
	assert.equal(hold.up[0].options.what, 'release')
})

test('the rest of the new actions say what Deckboy takes', async () => {
	assert.deepEqual(await press('tempo', { deck: 0, what: 'sync' }), ['TEMPO SYNC'])
	assert.deepEqual(await press('tempo', { deck: 0, what: 'set', bpm: 127.5 }), ['TEMPO SET 127.5'])
	assert.deepEqual(await press('vj_sound', { curve: 'cut' }), ['VJ SOUND CUT'])
	assert.deepEqual(await press('score_set', { field: 'Home Score', value: '14' }), ['SCOREFEED SET HomeScore 14'])
	assert.deepEqual(await press('score_set', { field: ' ', value: '14' }), [])
	assert.deepEqual(await press('score_clear', {}), ['SCOREFEED CLEAR'])
	assert.deepEqual(await press('upscale', { deck: 0, scale: '4', model: 'animation' }), ['UPSCALE 4 ANIMATION'])
	assert.deepEqual(await press('encode_convert', { deck: 0, which: 'selected' }), ['ENCODE'])
	assert.deepEqual(await press('encode_convert', { deck: 0, which: 'all' }), ['ENCODEALL'])
	assert.deepEqual(await press('encode_goal', { goal: 'scratch' }), ['ENCODEGOAL scratch'])
	assert.deepEqual(await press('encode_preset', { name: 'My walls' }), ['ENCODEPRESET My walls'])
	assert.deepEqual(await press('encode_queue', { what: 'pause' }), ['ENCODEPAUSE'])
	assert.deepEqual(await press('encode_queue', { what: 'cancel' }), ['ENCODECANCEL'])
	assert.deepEqual(await press('encode_back', { deck: 0 }), ['ENCODEBACK'])
	assert.deepEqual(await press('room_place', { deck: 2, x: -40, y: 60, seconds: 2.5 }), ['OBJECT PLAYLIST 2 AT -40 60 2.5'])
	assert.deepEqual(await press('room_place', { deck: 0, x: 0, y: 100, seconds: 0 }), ['OBJECT AT 0 100'])
	assert.deepEqual(await press('room_spread', { deck: 1, spread: 130 }), ['OBJECT PLAYLIST 1 SPREAD 100'])
	assert.deepEqual(await press('room_state', { deck: 1, what: 'stop' }), ['OBJECT PLAYLIST 1 STOP'])
	assert.deepEqual(await press('live_upscale', { deck: 0, state: 'off' }), ['LIVEUPSCALE OFF'])
	assert.deepEqual(await press('routing_map', { state: 'open' }), ['ROUTES OPEN'])
	assert.deepEqual(await press('output_scopes', { panel: 'falsecolour' }), ['OUTPUT SCOPES FALSECOLOUR'])
	assert.deepEqual(await press('end_action', { deck: 0, action: 'goto', target: 'Act 2' }), ['ENDACTION GOTO Act 2'])
	assert.deepEqual(await press('end_action', { deck: 0, action: 'goto', target: '' }), [])
	assert.deepEqual(await press('end_action', { deck: 0, action: 'hold', target: 'Act 2' }), ['ENDACTION HOLD'])
	assert.deepEqual(await press('face', { what: 'talk_quiet' }), ['FACE TALK QUIET'])
	assert.deepEqual(await press('tracker_pan', { channel: 3, pan: -40 }), ['MUSIC PAN 3 -40'])
	assert.deepEqual(await press('tracker_send', { channel: 3, send: 1, value: 100 }), ['MUSIC SEND 3 1 40'])
	assert.deepEqual(await press('tracker_send', { channel: 3, send: 2, value: 0 }), ['MUSIC SEND 3 2 00'])
	assert.deepEqual(await press('tracker_view', { view: 'fx' }), ['MUSIC VIEW FX'])
	assert.deepEqual(await press('tracker_bpm', { value: 140 }), ['MUSIC BPM 140'])
	assert.deepEqual(await press('sutekh_machine_lfo', { machine: '11', control: 'glow', what: 'rate', value: '0.5' }), [
		'SUTEKH LFO 11 glow RATE 0.5',
	])
})

test('the new feedbacks read STATUS, and stay dark on a Deckboy that does not send it', () => {
	const light = (id, options, state) => {
		const self = stubInstance()
		Object.assign(self.state, state)
		return buildFeedbacks(self)[id].callback({ options })
	}
	const now = {
		global: { focus: '1', vj: 'on', vj_sound: 'cut', music: 'pattern' },
		decks: new Map([[1, { eq_low: 'kill', eq_mid: '0', turntable: 'held', needle: 'on' }]]),
	}
	const cases = [
		['vj_mode_on', {}, true],
		['vj_sound_is', { curve: 'cut' }, true],
		['vj_sound_is', { curve: 'smooth' }, false],
		['deck_eq_killed', { deck: 0, band: 'low' }, true],
		['deck_eq_killed', { deck: 0, band: 'mid' }, false],
		['turntable_is', { deck: 1, state: 'held' }, true],
		['turntable_is', { deck: 1, state: 'on' }, true],
		['turntable_is', { deck: 1, state: 'needle' }, true],
		['tracker_playing', { what: 'any' }, true],
		['tracker_playing', { what: 'song' }, false],
	]
	for (const [id, options, want] of cases) {
		assert.equal(light(id, options, now), want, `${id} ${JSON.stringify(options)}`)
		assert.equal(light(id, options, {}), false, `${id} with no word of it`)
	}
})

// An operator's saved buttons name actions, feedbacks and options by id. One
// that goes missing turns a button into nothing, on a page nobody is editing.
test('no id that 1.2.7 had is gone', () => {
	const had = (
		'take go play pause stop rerack skip_next skip_prev select_next select_prev select_cue take_cue ' +
		'goto_cue seek clear panic take_all dash_tile sequence sequence_stop blackout master_volume ' +
		'master_dimmer deck_fader patch_point limiter output_fx_bypass loop shuffle focus_deck ' +
		'output_enable output_fullscreen output_display find find_next find_prev find_take vj_mode vj_mix ' +
		'vj_blend vj_tap vj_bpm vj_quantise vj_decks fx_add fx_amount fx_param fx_colour fx_choice fx_lfo ' +
		'fx_clear audiofx_add audiofx_amount audiofx_bypass audiofx_remove audiofx_clear fx_copy_paste ' +
		'code_set text_mode text_glyphs text_phrases multiview multiview_layout multiview_window motion ' +
		'mask_assign mask_invert mask_opacity slice_enable screens_window draw_undo draw_clear ' +
		'draw_playback midi_map_preset lessons bug_swat direction datamosh vj_link shader_load shader_set ' +
		'shader_lfo lumia_set lumia_lfo style_switch style_set style_colour style_clear wiggle ' +
		'geometry_spin pro_player illusion_set illusion_lfo neondrift_add neondrift_view neondrift_set ' +
		'neondrift_palette neondrift_paint neondrift_objects neondrift_mix neondrift_picture_on ' +
		'neondrift_file sutekh_add sutekh_machine sutekh_set sutekh_machine_set sutekh_machine_reset ' +
		'sutekh_bounce sutekh_detail sutekh_lfo swirl_mode swirl_palette swirl_set voice_say ' +
		'voice_character voice_mode voice_shape captions_live captions_source captions_show ' +
		'captions_layout captions_generate subtitles pad_set pad_release pad_mode pad_assign pad_slot ' +
		'render_control blend_row surf_drop surf_beach surf_clear surf_music surf_sky ripple_drop ' +
		'output_transition output_no_screen output_monitor group_make group_ungroup group_mode spoken ' +
		'crew info avsync_card avsync_screen avsync_measure output_flip layout playlist_name custom'
	).split(' ')
	for (const id of had) assert.ok(Object.hasOwn(actions, id), `action ${id} is gone`)
	for (const id of 'deck_status deck_has_live_cue cue_is_live cue_is_selected deck_remaining_below output_enabled output_health blackout_active connection_lost'.split(' '))
		assert.ok(Object.hasOwn(feedbacks, id), `feedback ${id} is gone`)
})
