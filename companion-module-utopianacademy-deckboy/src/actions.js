/*
 * Actions — every button press becomes one plain-text Deckboy command.
 *
 * Deckboy's remote vocabulary is much larger than this (see MANUAL.md §22);
 * what is exposed here is the set an operator drives from a Stream Deck during
 * a show. Anything else is reachable through the "Custom command" action at the
 * bottom, so the module never becomes the reason something isn't possible.
 */

import { MAX_DECKS, MAX_OUTPUTS } from './variables.js'

// The Lumia controls LUMIA takes by name (native/app/app_remote_command.ipp).
const LUMIA_CONTROLS = [
	'palette',
	'mode',
	'topbottom',
	'listens',
	'flow',
	'water',
	'ripple',
	'jet',
	'prism',
	'split',
	'focus',
	'shimmer',
	'mirrors',
	'angle',
	'spin',
	'lens',
	'glow',
	'bright',
	'trail',
]
// Their labels as the desk's inspector writes them (Bitfocus review of 1.1.0, N2).
const LUMIA_LABELS = {
	palette: 'Lasers (palette)',
	mode: 'Mode',
	topbottom: 'Top / bottom',
	listens: 'Listens',
	flow: 'Flow',
	water: 'Water',
	ripple: 'Ripple size',
	jet: 'Second jet',
	prism: 'Prism',
	split: 'Split',
	focus: 'Focus',
	shimmer: 'Shimmer',
	mirrors: 'Mirrors',
	angle: 'Panel angle',
	spin: 'Spin',
	lens: 'Lens',
	glow: 'Glow',
	bright: 'Brightness',
	trail: 'Trail',
}
// Two choices and two switches have no oscillator.
const LUMIA_NO_LFO = ['palette', 'mode', 'topbottom', 'listens']
// The Illusion controls ILLUSION takes by name; the pickers and FLIP have no oscillator.
const ILLUSION_CONTROLS = [
	'shape',
	'form',
	'flow',
	'flip',
	'palette',
	'size',
	'count',
	'edge',
	'speed',
	'centrex',
	'centrey',
	'grey',
	'hue1',
	'hue2',
	'rotation',
]
// Layer styles (Deckboy 0.99.432): STYLE <style> ON|OFF, their numbers, their colours.
const STYLE_KINDS = [
	'border',
	'shadow',
	'glow',
	'corners',
	'inner-shadow',
	'inner-glow',
	'bevel',
	'overlay',
	'gradient',
]
const STYLE_SETTINGS = ['size', 'distance', 'angle', 'softness', 'darkness', 'strength', 'radius']
const STYLE_COLOURS = ['border', 'shadow', 'glow', 'inner-glow', 'overlay', 'gradient-from', 'gradient-to']
const named = (ids) => ids.map((id) => ({ id, label: id[0].toUpperCase() + id.slice(1).replace('-', ' ') }))
// The turntable's ready-made records (native/core/turntable_art.hpp, kPressings).
const PRESSINGS = [
	'classic',
	'cherry',
	'ocean',
	'confetti',
	'halves',
	'seaglass',
	'sunset',
	'lime',
	'midnight',
	'clip',
]
const ILLUSION_NO_LFO = ['shape', 'form', 'flow', 'flip', 'palette']
// The Sutekh Time Tunneller's machines, in Deckboy's order (native/engine/sutekh_tunneller.hpp).
// Picked by number: several share a year.
const SUTEKH_MACHINES = [
	[1962, 'ANIMAC'],
	[1966, 'Slater'],
	[1968, 'Scanimate'],
	[1968, 'Siegel PCS'],
	[1969, 'Paik/Abe'],
	[1969, 'VIDIUM'],
	[1969, 'CVI Quantizer'],
	[1970, 'Beck DVS'],
	[1970, 'GROOVE'],
	[1971, 'Sandin IP'],
	[1972, 'Rutt/Etra'],
	[1974, 'Jones Colorizer'],
	[1974, 'Video Weaver'],
	[1974, 'EMS Spectre'],
	[1975, 'Jones Digitizer'],
	[1976, 'Chromaton 14'],
	[1976, 'Atari Video Music'],
	[1977, 'Jones Frame Buffer'],
	[1979, 'Chromachron'],
	[1979, 'Chromascope'],
	[1984, 'Fairlight CVI'],
	[1995, 'SoundScope'],
	[2008, 'LZX'],
	[2010, 'Milkymist'],
	[2011, 'Video Scope'],
	[2014, 'Ming Mecca'],
	[2015, 'Video Equations'],
	[2022, 'Waveblitter'],
	[2026, 'Videomancer'],
]
const SUTEKH_MACHINE_CHOICES = SUTEKH_MACHINES.map(([year, name], i) => ({
	id: String(i + 1),
	label: `${i + 1}  ${year} ${name}`,
}))
// Neon Drift's 0-100 controls, labelled as the desk's inspector labels them
// (LOOK takes degrees, 0 to 360, so it is the last and checked apart).
const NEONDRIFT_SLIDERS = [
	['speed', 'Speed'],
	['density', 'Density'],
	['size', 'Size'],
	['spin', 'Spin'],
	['ribbons', 'Ribbons'],
	['wind', 'Wind'],
	['bank', 'Bank'],
	['glow', 'Glow'],
	['lens', 'Lens'],
	['colour', 'Colour'],
	['bright', 'Brightness'],
	['look', 'Look (degrees)'],
]
// The kinds of thing whose numbers Neon Drift's MIX sets, as the remote names them.
const NEONDRIFT_KINDS = [
	'cubes', 'frames', 'triangles', 'lanterns', 'discs', 'balls', 'arrows', 'lamps', 'rings',
	'crystals', 'cages', 'pills', 'stars', 'drums', 'pictures', 'logos', 'models',
]
// Its 0-100 controls, labelled as the desk's inspector labels them.
const SUTEKH_SLIDERS = [
	['travel', 'Travel'],
	['linger', 'Linger'],
	['glide', 'Glide'],
	['speed', 'Speed'],
	['scale', 'Scale'],
	['colour', 'Colour'],
	['feedback', 'Feedback'],
	['listens', 'Listens'],
	['bright', 'Brightness'],
]
// Swirl's numbers: label, lowest, highest, whole numbers only (native/core/numeric_params.hpp).
const SWIRL_NUMBERS = {
	speed: ['Speed (-3 to 3; 0 holds still)', -3, 3, false],
	twist: ['Twist (0 to 4)', 0, 4, false],
	pixels: ['Pixels (64 to 960, whole)', 64, 960, true],
	colour: ['Colour (0 to 1, round the wheel)', 0, 1, false],
	zoom: ['Zoom (0.25 to 4)', 0.25, 4, false],
	flow: ['Flow (0 to 3)', 0, 3, false],
	centrex: ['Centre x (0 to 1)', 0, 1, false],
	centrey: ['Centre y (0 to 1)', 0, 1, false],
	bands: ['Bands (2 to 8, whole)', 2, 8, true],
}

export function buildActions(self) {
	const send = (cmd) => self.sendCommand(cmd)

	const deckOption = {
		type: 'number',
		label: 'Deck (0 = focused deck)',
		id: 'deck',
		default: 0,
		min: 0,
		max: MAX_DECKS,
		asInteger: true,
	}

	// A number option can be switched to an expression, and an expression can
	// come out empty, NaN or 2.5. Any of those used to go out as literal text --
	// MASTERVOL undefined, AUDIOFX 2.5 OFF. Returns the number, or null after
	// saying why the press did nothing.
	const number = (value, what, { integer = false } = {}) => {
		const n = Number(value)
		if (value === '' || value === null || value === undefined || !Number.isFinite(n)) {
			self.log('warn', `${what} is not a number (${JSON.stringify(value)}) — nothing sent`)
			return null
		}
		return integer ? Math.round(n) : n
	}

	// Fixed choices are stored lower case and sent the way Deckboy spells them.
	// String(...) because an action saved before its option existed hands the
	// callback undefined, and undefined.toUpperCase() throws.
	const choice = (value, fallback) => String(value ?? fallback).toUpperCase()

	// A button that names its deck acts on that deck and leaves focus where it
	// was. `DECK n <command>` runs the command on deck n -- but DECK also moves
	// Deckboy's focus there, which then silently retargeted every "focused deck"
	// button on the surface. So focus is put back afterwards.
	//
	// base 2.x resolves variables and expressions in option values BEFORE the
	// callback runs, and removed parseVariablesInString from both the class and
	// the callback context. Option values are read directly from here on.
	const withDeck = async (options, ...commands) => {
		const deck = number(options.deck ?? 0, 'Deck', { integer: true })
		if (deck === null) return
		if (deck <= 0) {
			for (const command of commands) send(command)
			return
		}
		for (const command of commands) send(`DECK ${deck} ${command}`)
		const focus = Number.parseInt(self.state.global?.focus, 10)
		if (Number.isFinite(focus) && focus > 0 && focus !== deck) send(`DECK ${focus}`)
	}

	// TURNTABLE takes its playlist's number itself, so focus never moves; with
	// none it means the focused one.
	const turntableSend = (options, command) => {
		const deck = number(options.deck ?? 0, 'Deck', { integer: true })
		if (deck !== null) send(`TURNTABLE ${deck > 0 ? `${deck} ` : ''}${command}`)
	}

	// OBJECT names a playlist itself too: the cue playing on it. With none it is
	// the focused playlist's selected cue.
	const roomSend = (options, command) => {
		const deck = number(options.deck ?? 0, 'Deck', { integer: true })
		if (deck !== null) send(`OBJECT ${deck > 0 ? `PLAYLIST ${deck} ` : ''}${command}`)
	}

	// Cue numbers are 1-based positions. An empty one -- a cleared field, a
	// variable with nothing in it -- used to send a bare SELECT, which Deckboy
	// refused, and then TAKE anyway: whatever was selected went on air.
	const cueNumber = (value) => {
		const text = String(value ?? '').trim()
		if (!/^[1-9]\d*$/.test(text)) {
			self.log('warn', `Cue number ${JSON.stringify(text)} is not a cue position — nothing sent`)
			return null
		}
		return text
	}

	const simple = (name, command, description) => ({
		name,
		description,
		options: [deckOption],
		callback: async ({ options }) => withDeck(options, command),
	})

	// A text field that must not be empty: its trimmed text, or '' with a warning
	// in the log, so an empty field never silently does nothing (Bitfocus review
	// of 1.1.0, item L1: the same pattern as Mask invert).
	const required = (value, what) => {
		const text = String(value ?? '').trim()
		if (!text) self.log('warn', `${what} is empty — nothing sent`)
		return text
	}

	// The oscillator settings every LFO verb shares (FX LFO, LUMIA LFO, SHADER LFO).
	const lfoSettingOption = () => ({
		type: 'dropdown',
		disableAutoExpression: true,
		label: 'Setting',
		id: 'what',
		default: 'on',
		choices: [
			{ id: 'on', label: 'On' },
			{ id: 'off', label: 'Off' },
			{ id: 'shape', label: 'Shape' },
			{ id: 'rate', label: 'Rate (Hz)' },
			{ id: 'depth', label: 'Depth' },
			{ id: 'phase', label: 'Phase' },
			{ id: 'sync', label: 'Follow the tempo' },
			{ id: 'beats', label: 'Cycle length in beats' },
			{ id: 'listen', label: 'Listens to: auto, playlist or input (audio shapes)' },
			{ id: 'amount', label: 'Amount 0-100 (Pulse, Spring, Stairs, Stutter, Clock)' },
			{ id: 'spin', label: 'Spin right or left (angles only)' },
		],
	})
	const onOffOption = () => ({
		type: 'dropdown',
		disableAutoExpression: true,
		label: 'State',
		id: 'state',
		default: 'on',
		choices: [
			{ id: 'on', label: 'On' },
			{ id: 'off', label: 'Off' },
		],
	})
	const padDeckOption = () => ({
		type: 'number',
		label: 'Deck',
		id: 'deck',
		default: 1,
		min: 1,
		max: MAX_DECKS,
		asInteger: true,
	})

	return {
		take: simple('Take (cue selected cue live)', 'TAKE'),
		go: simple('GO (play/pause, or take when idle)', 'GO'),
		play: simple('Play / resume', 'PLAY'),
		pause: simple('Pause', 'PAUSE'),
		stop: simple('Stop', 'STOP'),
		rerack: simple('Rerack (hold first frame)', 'RERACK'),
		skip_next: simple('Skip to next cue', 'SKIP'),
		skip_prev: simple('Skip to previous cue', 'SKIPBACK'),
		select_next: simple('Select next cue', 'NEXT'),
		select_prev: simple('Select previous cue', 'PREV'),

		select_cue: {
			name: 'Select cue by number',
			description: 'Selects without taking it live. Cue numbers are 1-based.',
			options: [deckOption, { type: 'textinput', label: 'Cue number', id: 'cue', default: '1', useVariables: true }],
			callback: async ({ options }) => {
				const cue = cueNumber(options.cue)
				if (cue !== null) await withDeck(options, `SELECT ${cue}`)
			},
		},

		take_cue: {
			name: 'Take cue by number',
			description: 'Selects the cue and takes it live in one press.',
			options: [deckOption, { type: 'textinput', label: 'Cue number', id: 'cue', default: '1', useVariables: true }],
			// One command, so the select and the take land on the same deck.
			callback: async ({ options }) => {
				const cue = cueNumber(options.cue)
				if (cue !== null) await withDeck(options, `TAKE ${cue}`)
			},
		},

		goto_cue: {
			name: 'Goto cue by id or name',
			options: [
				deckOption,
				{ type: 'textinput', label: 'Cue id or name', id: 'token', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const token = String(options.token ?? '')
				if (token.trim().length > 0) await withDeck(options, `GOTO ${token}`)
			},
		},

		seek: {
			name: 'Seek (relative or absolute)',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Mode',
					id: 'mode',
					default: 'rel',
					choices: [
						{ id: 'rel', label: 'Relative (+/- seconds)' },
						{ id: 'abs', label: 'Absolute (seconds from start)' },
					],
				},
				{ type: 'textinput', label: 'Seconds', id: 'seconds', default: '10', useVariables: true },
			],
			callback: async ({ options }) => {
				// Checked like every other number, but sent as typed, so a relative
				// "-5" keeps its sign. A blank or text value sends nothing.
				// RELATIVE IS ALWAYS SIGNED. Deckboy reads a bare SEEK number as a
				// time from the start, so the default "10" in Relative mode used
				// to jump the cue to 0:10. It goes as "+10".
				const secs = String(options.seconds ?? '').trim()
				if (number(secs, 'Seconds') === null) return
				const relative = /^[+-]/.test(secs) ? secs : `+${secs}`
				await withDeck(options, options.mode === 'abs' ? `SEEKPOS ${secs}` : `SEEK ${relative}`)
			},
		},

		clear: { name: 'Clear output to black', options: [], callback: () => send('CLEAR') },
		panic: { name: 'PANIC (run panic profile)', options: [], callback: () => send('PANIC') },
		take_all: {
			name: 'Take all playlists',
			description: 'The selected cue on every playlist at once, like TAKE ALL on the desk.',
			options: [],
			callback: () => send('ALLTAKE'),
		},
		dash_tile: {
			name: 'Run dashboard tile',
			description: 'Presses a DASH tile. A tile holding a sequence runs it; pressing it again while it runs stops it.',
			options: [{ type: 'number', label: 'Tile', id: 'tile', default: 1, min: 1, max: 512, asInteger: true }],
			callback: ({ options }) => {
				const tile = number(options.tile, 'Tile', { integer: true })
				if (tile === null) return
				if (tile < 1) {
					self.log('warn', `Tile ${tile} is not a dashboard tile (1 or more) — nothing sent`)
					return
				}
				send(`DASH ${tile}`)
			},
		},
		sequence: {
			name: 'Run a sequence',
			description: 'Deckboy commands separated by ";", with WAIT <seconds> between them.',
			options: [
				{
					type: 'textinput',
					label: 'Steps',
					id: 'steps',
					default: 'DECK 1 TAKE 1 ; WAIT 2 ; DECK 2 TAKE 1',
					useVariables: true,
				},
			],
			callback: async ({ options }) => {
				const steps = required(options.steps, 'Sequence steps')
				if (steps) send(`SEQ ${steps}`)
			},
		},
		sequence_stop: { name: 'Stop running sequences', options: [], callback: () => send('SEQ STOP') },
		blackout: {
			name: 'Blackout',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Toggle' },
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => send(`BLACKOUT ${choice(options.state, 'toggle')}`),
		},

		master_volume: {
			name: 'Master volume',
			options: [{ type: 'number', label: 'Percent', id: 'value', default: 100, min: 0, max: 200 }],
			callback: ({ options }) => {
				const value = number(options.value, 'Master volume')
				if (value !== null) send(`MASTERVOL ${value}`)
			},
		},
		master_dimmer: {
			name: 'Master dimmer',
			options: [{ type: 'number', label: 'Percent', id: 'value', default: 100, min: 0, max: 100 }],
			callback: ({ options }) => {
				const value = number(options.value, 'Master dimmer')
				if (value !== null) send(`DIMMER ${value}`)
			},
		},
		deck_fader: {
			name: 'Deck fader',
			options: [deckOption, { type: 'number', label: 'Percent', id: 'value', default: 100, min: 0, max: 100 }],
			callback: async ({ options }) => {
				const value = number(options.value, 'Deck fader')
				if (value !== null) await withDeck(options, `VOLUME ${value}`)
			},
		},

		// Audio routing (Deckboy 0.99.422). PATCH needs the playlist's number,
		// so a "focused deck" button names the deck the last STATUS said had
		// focus, and sends nothing if it has not heard yet.
		patch_point: {
			name: 'Patch a playlist to a named output',
			description:
				'A playlist into one of the names in Deckboy’s Settings → Audio → OUTPUTS (FOH, SUB, PRESS FEED …), at a level or off.',
			options: [
				deckOption,
				{ type: 'textinput', label: 'Output name', id: 'output', default: '', useVariables: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Send',
					id: 'send',
					default: 'level',
					choices: [
						{ id: 'level', label: 'At the level below' },
						{ id: 'off', label: 'Off' },
					],
				},
				{ type: 'number', label: 'Level (dB, -48 to +6)', id: 'db', default: 0, min: -48, max: 6, step: 0.5 },
			],
			callback: ({ options }) => {
				let deck = number(options.deck ?? 0, 'Deck', { integer: true })
				if (deck === null) return
				if (deck <= 0) deck = Number.parseInt(self.state.global?.focus, 10)
				if (!Number.isFinite(deck) || deck <= 0) {
					self.log('warn', 'No focused deck known yet — nothing sent')
					return
				}
				const output = String(options.output ?? '').trim()
				if (output.length === 0) {
					self.log('warn', 'Output name is empty — nothing sent')
					return
				}
				if (choice(options.send, 'level') === 'OFF') {
					send(`PATCH ${deck} ${output} OFF`)
					return
				}
				const db = number(options.db, 'Level')
				if (db !== null) send(`PATCH ${deck} ${output} ${Math.min(6, Math.max(-48, db))}`)
			},
		},
		limiter: {
			name: 'Output limiter on / off',
			description:
				'The ceiling on a playback device, after everything on it is mixed (Settings → Audio → OUTPUT EFFECTS).',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
				{
					type: 'textinput',
					label: 'Device (empty: the focused deck’s)',
					id: 'device',
					default: '',
					useVariables: true,
				},
			],
			callback: ({ options }) => {
				const device = String(options.device ?? '').trim()
				send(`LIMITER ${choice(options.state, 'on')}${device ? ` DEVICE ${device}` : ''}`)
			},
		},
		output_fx_bypass: {
			name: 'Output effects: bypass all (A/B)',
			description: 'Takes a device’s whole output chain out, the limiter included, while on.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Bypass',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On (chain out)' },
						{ id: 'off', label: 'Off (chain in)' },
					],
				},
				{
					type: 'textinput',
					label: 'Device (empty: the focused deck’s)',
					id: 'device',
					default: '',
					useVariables: true,
				},
			],
			callback: ({ options }) => {
				const device = String(options.device ?? '').trim()
				send(`OUTPUTFX BYPASS ${choice(options.state, 'on')}${device ? ` DEVICE ${device}` : ''}`)
			},
		},

		loop: {
			name: 'Toggle loop on selected cue',
			options: [deckOption],
			callback: async ({ options }) => withDeck(options, 'LOOP TOGGLE'),
		},
		shuffle: {
			name: 'Toggle shuffle',
			options: [deckOption],
			callback: async ({ options }) => withDeck(options, 'SHUFFLE TOGGLE'),
		},

		focus_deck: {
			name: 'Focus deck',
			options: [{ type: 'number', label: 'Deck', id: 'deck', default: 1, min: 1, max: MAX_DECKS, asInteger: true }],
			callback: ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				if (deck !== null) send(`DECK ${deck}`)
			},
		},

		output_enable: {
			name: 'Output on / off',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Toggle' },
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => send(`VIDEO OUTPUT ${choice(options.state, 'toggle')}`),
		},
		output_fullscreen: {
			name: 'Toggle output fullscreen',
			options: [],
			callback: () => send('FULLSCREEN'),
		},
		output_display: {
			name: 'Send focused output to display',
			options: [
				{ type: 'number', label: 'Display (1-based)', id: 'display', default: 1, min: 1, max: 16, asInteger: true },
			],
			callback: ({ options }) => {
				const display = number(options.display, 'Display', { integer: true })
				if (display !== null) send(`DISPLAY ${display}`)
			},
		},

		find: {
			name: 'Find cue (set search token)',
			options: [{ type: 'textinput', label: 'Search text', id: 'token', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const token = String(options.token ?? '')
				send(token.trim().length > 0 ? `FIND ${token}` : 'FINDCLEAR')
			},
		},
		find_next: { name: 'Find: next match', options: [], callback: () => send('FINDNEXT') },
		find_prev: { name: 'Find: previous match', options: [], callback: () => send('FINDPREV') },
		find_take: { name: 'Find: take current match', options: [], callback: () => send('FINDTAKE') },

		// ── VJ mode ─────────────────────────────────────────────────────────
		//
		// These are the ones a hardware surface earns its keep on. A crossfader
		// and a tap tempo are exactly what you do not want to reach for with a
		// mouse, which is the whole argument for the surface.
		vj_mode: {
			name: 'VJ mode',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => send(`VJ ${choice(options.state, 'toggle')}`),
		},
		vj_mix: {
			name: 'VJ crossfader',
			description: 'Where the fader sits: 0 is all deck A, 1 is all deck B.',
			options: [{ type: 'number', label: 'Position', id: 'value', default: 0.5, min: 0, max: 1, step: 0.01 }],
			callback: ({ options }) => {
				const value = number(options.value, 'Crossfader position')
				if (value !== null) send(`VJ MIX ${value}`)
			},
		},
		vj_blend: {
			name: 'VJ blend mode',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Blend',
					id: 'blend',
					default: 'dissolve',
					choices: [
						{ id: 'dissolve', label: 'Dissolve' },
						{ id: 'add', label: 'Add' },
						{ id: 'multiply', label: 'Multiply' },
					],
				},
			],
			callback: ({ options }) => send(`VJ BLEND ${options.blend ?? 'dissolve'}`),
		},
		vj_tap: {
			name: 'VJ tap tempo',
			description: 'Tap four times or more. Taps over two seconds apart start again.',
			options: [],
			callback: () => send('VJ TAP'),
		},
		vj_bpm: {
			name: 'VJ tempo (BPM)',
			options: [{ type: 'number', label: 'BPM', id: 'value', default: 120, min: 20, max: 300 }],
			callback: ({ options }) => {
				const value = number(options.value, 'BPM')
				if (value !== null) send(`VJ BPM ${value}`)
			},
		},
		vj_quantise: {
			name: 'VJ quantised takes',
			description:
				'Hold takes until the next beat, or the next 1, 2 or 4 bars, so what you do lands on the music. On keeps the length that was set.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Wait for',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On (keep the length)' },
						{ id: 'beat', label: 'The next beat' },
						{ id: '1', label: 'The next bar' },
						{ id: '2', label: 'The next 2 bars' },
						{ id: '4', label: 'The next 4 bars' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => send(`VJ QUANTISE ${choice(options.state, 'on')}`),
		},
		vj_decks: {
			name: 'VJ deck assignment',
			description: 'Which decks sit on the A and B sides of the crossfader.',
			options: [
				{ type: 'number', label: 'Deck A', id: 'a', default: 1, min: 1, max: MAX_DECKS, asInteger: true },
				{ type: 'number', label: 'Deck B', id: 'b', default: 2, min: 1, max: MAX_DECKS, asInteger: true },
			],
			callback: ({ options }) => {
				const a = number(options.a, 'Deck A', { integer: true })
				const b = number(options.b, 'Deck B', { integer: true })
				if (a !== null && b !== null) send(`VJ DECKS ${a} ${b}`)
			},
		},

		// ── Effects ─────────────────────────────────────────────────────────
		fx_add: {
			name: 'Add an effect',
			description: 'Adds to the selected cue. The token is the effect name, e.g. schlieren.',
			options: [
				{ type: 'textinput', label: 'Effect', id: 'effect', default: '', useVariables: true },
				{ type: 'number', label: 'Amount', id: 'amount', default: 1, min: 0, max: 1, step: 0.01 },
			],
			callback: async ({ options }) => {
				const effect = required(options.effect, 'Effect')
				const amount = number(options.amount, 'Amount')
				if (effect.length > 0 && amount !== null) send(`FX ADD ${effect} ${amount}`)
			},
		},
		fx_amount: {
			name: 'Effect amount',
			options: [
				{ type: 'number', label: 'Effect number', id: 'index', default: 1, min: 1, max: 32, asInteger: true },
				{ type: 'number', label: 'Amount', id: 'value', default: 1, min: 0, max: 1, step: 0.01 },
			],
			callback: ({ options }) => {
				const index = number(options.index, 'Effect number', { integer: true })
				const value = number(options.value, 'Amount')
				if (index !== null && value !== null) send(`FX AMOUNT ${index} ${value}`)
			},
		},
		fx_param: {
			name: 'Effect parameter',
			description:
				"The effect's own shaping controls, A to F. E and F are on the effects that have a fifth and sixth (Chladni, Melt, Tape).",
			options: [
				{ type: 'number', label: 'Effect number', id: 'index', default: 1, min: 1, max: 32, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Parameter',
					id: 'slot',
					default: 'A',
					choices: ['A', 'B', 'C', 'D', 'E', 'F'].map((id) => ({ id, label: id })),
				},
				{ type: 'number', label: 'Value', id: 'value', default: 0.5, min: 0, max: 1, step: 0.01 },
			],
			callback: ({ options }) => {
				const index = number(options.index, 'Effect number', { integer: true })
				const value = number(options.value, 'Value')
				if (index !== null && value !== null) send(`FX PARAM ${index} ${choice(options.slot, 'A')} ${value}`)
			},
		},
		// Companion's own colour picker, so a button can say "flash red" or
		// "replace with the brand blue" without working out a 0-1 hue.
		fx_colour: {
			name: 'Effect colour',
			description:
				"An effect's colour: what a strobe flashes to or the edges line, or as a hue, the colour Colour tints toward or Colour Replace changes from or to. Needs Deckboy 0.99.423 or later.",
			options: [
				{ type: 'number', label: 'Effect number', id: 'index', default: 1, min: 1, max: 32, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Which colour',
					id: 'slot',
					default: 'own',
					choices: [
						{ id: 'own', label: "The effect's own colour (strobe, edges)" },
						{ id: 'a', label: 'A, as a hue (colour replace: from)' },
						{ id: 'c', label: 'C, as a hue (colour: tint colour; colour replace: to)' },
					],
				},
				{ type: 'colorpicker', label: 'Colour', id: 'colour', default: 0xff2040, returnType: 'number' },
			],
			callback: ({ options }) => {
				const index = number(options.index, 'Effect number', { integer: true })
				const value = Number(options.colour)
				if (index === null) return
				if (
					options.colour === '' ||
					options.colour === null ||
					options.colour === undefined ||
					!Number.isFinite(value)
				) {
					self.log('warn', `Colour is not a colour (${JSON.stringify(options.colour)}) — nothing sent`)
					return
				}
				const hex = '#' + (value & 0xffffff).toString(16).padStart(6, '0')
				const slot = String(options.slot ?? 'own')
				send(slot === 'own' ? `FX COLOUR ${index} ${hex}` : `FX COLOUR ${index} ${slot.toUpperCase()} ${hex}`)
			},
		},
		// An effect's CHOICES: a setting from a list (Melt's direction and
		// material, Tape's speed and interference). By name or by number.
		fx_choice: {
			name: 'Effect choice',
			description:
				"An effect's setting from a list, by name: Melt direction (down, up, sideways) and material (bright, whole picture, liquid); Tape speed (SP, LP, EP) and interference (none, phone, dimmer, radio). Needs the Deckboy release with Melt and Tape.",
			options: [
				{ type: 'number', label: 'Effect number', id: 'index', default: 1, min: 1, max: 32, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Choice',
					id: 'slot',
					default: 'A',
					choices: [
						{ id: 'A', label: 'A (Melt direction, Tape speed)' },
						{ id: 'B', label: 'B (Melt material, Tape interference)' },
					],
				},
				{ type: 'textinput', label: 'Value (name or number)', id: 'value', default: 'down', useVariables: true },
			],
			callback: async ({ options }) => {
				const index = number(options.index, 'Effect number', { integer: true })
				const value = index === null ? '' : required(options.value, 'Choice')
				if (index !== null && value) send(`FX CHOICE ${index} ${choice(options.slot, 'A')} ${value}`)
			},
		},
		fx_lfo: {
			name: 'Effect parameter LFO',
			description:
				'Hand a parameter to an oscillator. A to D are the first four parameters, E is the effect amount, F and G the fifth and sixth parameters.',
			options: [
				{ type: 'number', label: 'Effect number', id: 'index', default: 1, min: 1, max: 32, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Parameter',
					id: 'slot',
					default: 'A',
					choices: [
						{ id: 'A', label: 'A' },
						{ id: 'B', label: 'B' },
						{ id: 'C', label: 'C' },
						{ id: 'D', label: 'D' },
						{ id: 'E', label: 'E (amount)' },
						{ id: 'F', label: 'F (fifth parameter)' },
						{ id: 'G', label: 'G (sixth parameter)' },
					],
				},
				lfoSettingOption(),
				{
					type: 'textinput',
					label: 'Value (blank for on/off)',
					id: 'value',
					default: '',
					useVariables: true,
				},
			],
			callback: async ({ options }) => {
				const index = number(options.index, 'Effect number', { integer: true })
				if (index === null) return
				const value = String(options.value ?? '').trim()
				send(`FX LFO ${index} ${choice(options.slot, 'A')} ${options.what ?? 'on'}${value ? ' ' + value : ''}`)
			},
		},
		fx_clear: {
			name: 'Clear the effect chain',
			options: [],
			callback: () => send('FX CLEAR'),
		},

		// -- Audio effects ---------------------------------------------------
		// The ear's half of the block above, and deliberately the same shape:
		// one action per control, the slot addressed by its 1-based position,
		// which is what AUDIOFX prints when you read the chain back.
		//
		// Amounts and parameters are PERCENTAGES here, because that is what the
		// verb takes and what the inspector shows. The picture actions above
		// use 0-1 because FX does; mixing the two notations inside one module
		// would be a trap, so each half matches the verb it drives.
		audiofx_add: {
			name: 'Add an audio effect',
			description:
				'Adds to the selected cue. Five of these follow the cue itself: picture, ' +
				'placement, seam, framelock and suspend.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Effect',
					id: 'effect',
					default: 'comp',
					choices: [
						{ id: 'hpf', label: 'hpf' },
						{ id: 'lpf', label: 'lpf' },
						{ id: 'tilt', label: 'tilt' },
						{ id: 'comp', label: 'comp' },
						{ id: 'gate', label: 'gate' },
						{ id: 'delay', label: 'delay' },
						{ id: 'reverb', label: 'reverb' },
						{ id: 'width', label: 'width' },
						{ id: 'binaural', label: 'binaural' },
						{ id: 'picture', label: 'picture' },
						{ id: 'placement', label: 'placement' },
						{ id: 'seam', label: 'seam' },
						{ id: 'framelock', label: 'framelock' },
						{ id: 'suspend', label: 'suspend' },
					],
				},
				{ type: 'number', label: 'Amount %', id: 'amount', default: 100, min: 0, max: 100 },
			],
			callback: ({ options }) => {
				const amount = number(options.amount, 'Amount')
				if (amount !== null) send(`AUDIOFX ADD ${options.effect ?? 'comp'} ${amount}`)
			},
		},
		audiofx_amount: {
			name: 'Audio effect amount',
			options: [
				{ type: 'number', label: 'Slot', id: 'index', default: 1, min: 1, max: 8, asInteger: true },
				{ type: 'number', label: 'Amount %', id: 'value', default: 100, min: 0, max: 100 },
			],
			callback: ({ options }) => {
				const index = number(options.index, 'Slot', { integer: true })
				const value = number(options.value, 'Amount')
				if (index !== null && value !== null) send(`AUDIOFX ${index} ${value}`)
			},
		},
		audiofx_bypass: {
			name: 'Bypass an audio effect',
			description: 'Takes it out of the chain but keeps its settings.',
			options: [
				{ type: 'number', label: 'Slot', id: 'index', default: 1, min: 1, max: 8, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'Bypassed' },
						{ id: 'off', label: 'Active' },
					],
				},
			],
			callback: ({ options }) => {
				const index = number(options.index, 'Slot', { integer: true })
				if (index !== null) send(`AUDIOFX ${index} BYPASS ${choice(options.state, 'on')}`)
			},
		},
		audiofx_remove: {
			name: 'Remove an audio effect',
			options: [{ type: 'number', label: 'Slot', id: 'index', default: 1, min: 1, max: 8, asInteger: true }],
			callback: ({ options }) => {
				const index = number(options.index, 'Slot', { integer: true })
				if (index !== null) send(`AUDIOFX ${index} OFF`)
			},
		},
		audiofx_clear: {
			name: 'Clear the audio chain',
			options: [],
			callback: () => send('AUDIOFX CLEAR'),
		},
		fx_copy_paste: {
			name: 'Copy or paste an effect chain',
			description: 'The chain only — not geometry, fades or crop.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Action',
					id: 'action',
					default: 'copy',
					choices: [
						{ id: 'copy', label: 'Copy' },
						{ id: 'paste', label: 'Paste' },
					],
				},
			],
			callback: ({ options }) => send(`FX ${choice(options.action, 'copy')}`),
		},
		code_set: {
			name: 'Set the code source expression',
			description:
				'One expression, or three separated by commas for red, green and blue. Refused if it does not compile.',
			options: [{ type: 'textinput', label: 'Expression', id: 'expression', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const expression = required(options.expression, 'Expression')
				if (expression) send(`CODE SET ${expression}`)
			},
		},

		text_mode: {
			name: 'Video synth: text mode on/off',
			description: 'Switch the selected video synth cue between pixels and a character grid.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => send(`ASCII ${choice(options.state, 'toggle')}`),
		},

		text_glyphs: {
			name: 'Video synth: custom glyphs',
			description: 'Characters the picture is built from, darkest first. Empty restores the chosen glyph set.',
			options: [{ type: 'textinput', label: 'Characters', id: 'glyphs', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const glyphs = String(options.glyphs ?? '').trim()
				send(glyphs.length > 0 ? `ASCII GLYPHS ${glyphs}` : 'ASCII GLYPHS')
			},
		},

		text_phrases: {
			name: 'Video synth: phrases',
			description: 'Words to surface in the character field, separated by | . Empty clears them.',
			options: [
				{ type: 'textinput', label: 'Phrases', id: 'phrases', default: '', useVariables: true },
				{ type: 'number', label: 'Hold (seconds, 0 hides)', id: 'hold', default: 2.5, min: 0, max: 60 },
			],
			callback: async ({ options }) => {
				const phrases = String(options.phrases ?? '').trim()
				send(phrases.length > 0 ? `ASCII PHRASES ${phrases}` : 'ASCII PHRASES')
				const hold = number(options.hold, 'Hold')
				if (hold !== null) send(`ASCII HOLD ${hold}`)
			},
		},

		multiview: {
			name: 'Multiview: on / off',
			options: [
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'toggle',
					disableAutoExpression: true,
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => send(`MULTIVIEW ${choice(options.state, 'toggle')}`),
		},

		multiview_layout: {
			name: 'Multiview: layout',
			options: [
				{
					type: 'dropdown',
					label: 'Layout',
					id: 'layout',
					default: 'grid',
					disableAutoExpression: true,
					choices: [
						{ id: 'grid', label: 'Even grid' },
						{ id: 'big', label: 'One big, the rest beside it' },
						{ id: 'bigtop', label: 'One big on top' },
						{ id: 'twotop', label: 'Two big on top' },
					],
				},
			],
			callback: ({ options }) => send(`MULTIVIEW LAYOUT ${choice(options.layout, 'grid')}`),
		},

		multiview_window: {
			name: 'Multiview: what a window shows',
			description: 'The playlist or output number is used only when you choose Playlist or Output.',
			options: [
				{ type: 'number', label: 'Window', id: 'window', default: 1, min: 1, max: 24, asInteger: true },
				{
					type: 'dropdown',
					label: 'Shows',
					id: 'source',
					default: 'programme',
					disableAutoExpression: true,
					choices: [
						{ id: 'programme', label: 'Programme' },
						{ id: 'deck', label: 'Playlist' },
						{ id: 'output', label: 'Output' },
						{ id: 'next', label: 'Next cue' },
						{ id: 'clock', label: 'Clock' },
						{ id: 'scopes', label: 'Scopes' },
						{ id: 'empty', label: 'Empty' },
					],
				},
				{
					type: 'number',
					label: 'Playlist or output number',
					id: 'number',
					default: 1,
					min: 1,
					max: Math.max(MAX_DECKS, MAX_OUTPUTS),
					asInteger: true,
					isVisibleExpression: `$(options:source) == 'deck' || $(options:source) == 'output'`,
				},
			],
			callback: ({ options }) => {
				const windowNumber = number(options.window, 'Window', { integer: true })
				if (windowNumber === null) return
				const source = choice(options.source, 'programme')
				if (source === 'DECK' || source === 'OUTPUT') {
					const which = number(options.number, 'Playlist or output number', { integer: true })
					if (which === null) return
					send(`MULTIVIEW WINDOW ${windowNumber} ${source}${which}`)
				} else {
					send(`MULTIVIEW WINDOW ${windowNumber} ${source}`)
				}
			},
		},

		motion: {
			name: 'Motion: on / off',
			description: 'Motion control reads a camera or a playlist. Set it up in Settings > Audio > MOTION CONTROL.',
			options: [
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'on',
					disableAutoExpression: true,
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => send(`MOTION ${choice(options.state, 'on')}`),
		},

		mask_assign: {
			name: 'Mask: put on or take off',
			description: 'Type the mask id, for example m1 (MASK LIST shows them). Leave it empty to take the mask off.',
			options: [
				{ type: 'textinput', label: 'Mask id', id: 'mask', default: 'm1', useVariables: true },
				{
					type: 'dropdown',
					label: 'Where',
					id: 'where',
					default: 'output',
					disableAutoExpression: true,
					choices: [
						{ id: 'cue', label: 'The selected cue' },
						{ id: 'layer', label: 'One playlist on an output' },
						{ id: 'output', label: 'A whole output' },
						{ id: 'matte', label: 'The matte of an output' },
					],
				},
				{
					type: 'number',
					label: 'Output',
					id: 'output',
					default: 1,
					min: 1,
					max: MAX_OUTPUTS,
					asInteger: true,
					isVisibleExpression: `$(options:where) != 'cue'`,
				},
				{
					type: 'number',
					label: 'Playlist',
					id: 'playlist',
					default: 1,
					min: 1,
					max: MAX_DECKS,
					asInteger: true,
					isVisibleExpression: `$(options:where) == 'layer'`,
				},
			],
			callback: ({ options }) => {
				const mask = String(options.mask ?? '').trim() || 'NONE'
				const where = choice(options.where, 'output')
				if (where === 'CUE') {
					send(`MASK ASSIGN ${mask} CUE`)
					return
				}
				const output = number(options.output, 'Output', { integer: true })
				if (output === null) return
				if (where === 'LAYER') {
					const playlist = number(options.playlist, 'Playlist', { integer: true })
					if (playlist === null) return
					send(`MASK ASSIGN ${mask} LAYER ${output} ${playlist}`)
				} else {
					send(`MASK ASSIGN ${mask} ${where} ${output}`)
				}
			},
		},

		mask_invert: {
			name: 'Mask: invert',
			options: [
				{ type: 'textinput', label: 'Mask id', id: 'mask', default: 'm1', useVariables: true },
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'toggle',
					disableAutoExpression: true,
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => {
				const mask = String(options.mask ?? '').trim()
				if (!mask) {
					self.log('warn', 'Mask invert has no mask id: nothing sent')
					return
				}
				send(`MASK SET ${mask} INVERT ${choice(options.state, 'toggle')}`)
			},
		},

		mask_opacity: {
			name: 'Mask: opacity',
			options: [
				{ type: 'textinput', label: 'Mask id', id: 'mask', default: 'm1', useVariables: true },
				{ type: 'number', label: 'Opacity (%)', id: 'opacity', default: 100, min: 0, max: 100 },
			],
			callback: ({ options }) => {
				const mask = String(options.mask ?? '').trim()
				const opacity = number(options.opacity, 'Opacity')
				if (!mask) {
					self.log('warn', 'Mask opacity has no mask id: nothing sent')
					return
				}
				if (opacity !== null) send(`MASK SET ${mask} OPACITY ${opacity}`)
			},
		},

		slice_enable: {
			name: 'Slice: on / off',
			description: 'Acts on the output selected in Deckboy.',
			options: [
				{ type: 'number', label: 'Slice', id: 'slice', default: 1, min: 1, max: 16, asInteger: true },
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'on',
					disableAutoExpression: true,
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => {
				const slice = number(options.slice, 'Slice', { integer: true })
				if (slice !== null) send(`SLICE ${slice} ${choice(options.state, 'on')}`)
			},
		},

		screens_window: {
			name: 'Screens window: open / close',
			options: [
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'on',
					disableAutoExpression: true,
					choices: [
						{ id: 'on', label: 'Open' },
						{ id: 'off', label: 'Close' },
					],
				},
			],
			callback: ({ options }) => send(`SCREENS ${choice(options.state, 'on')}`),
		},

		draw_undo: {
			name: 'Draw: undo the last stroke',
			description: 'Acts on the selected Draw cue.',
			options: [],
			callback: () => send('DRAW UNDO'),
		},

		draw_clear: {
			name: 'Draw: clear the drawing',
			description: 'Acts on the selected Draw cue.',
			options: [],
			callback: () => send('DRAW CLEAR'),
		},

		draw_playback: {
			name: 'Draw: how it plays',
			description: 'Acts on the selected Draw cue.',
			options: [
				{
					type: 'dropdown',
					label: 'Plays as',
					id: 'playback',
					default: 'replay',
					disableAutoExpression: true,
					choices: [
						{ id: 'still', label: 'Still' },
						{ id: 'flipbook', label: 'Flipbook' },
						{ id: 'replay', label: 'Replay the strokes' },
					],
				},
			],
			callback: ({ options }) => send(`DRAW PLAYBACK ${choice(options.playback, 'replay').toLowerCase()}`),
		},

		midi_map_preset: {
			name: 'MIDI map: add a ready-made map',
			description: 'Adds rows to the MIDI map on the Deckboy computer. Use it once, during setup.',
			options: [
				{
					type: 'dropdown',
					label: 'Controller',
					id: 'preset',
					default: 'nanokontrol2',
					disableAutoExpression: true,
					choices: [
						{ id: 'nanokontrol2', label: 'KORG nanoKONTROL2' },
						{ id: 'launchcontrolxl', label: 'Novation Launch Control XL' },
						{ id: 'apcminimk2', label: 'AKAI APC mini mk2' },
						{ id: 'apc40mk2', label: 'AKAI APC40 mkII' },
					],
				},
			],
			callback: ({ options }) => send(`MIDIMAP PRESET ${String(options.preset ?? 'nanokontrol2')}`),
		},

		lessons: {
			name: 'Lessons: open / close the list',
			options: [
				{
					type: 'dropdown',
					label: 'State',
					id: 'state',
					default: 'open',
					disableAutoExpression: true,
					choices: [
						{ id: 'open', label: 'Open' },
						{ id: 'close', label: 'Close' },
					],
				},
			],
			callback: ({ options }) => send(`LESSONS ${choice(options.state, 'open')}`),
		},

		bug_swat: {
			name: 'Bug Swat: start the game',
			description: 'Plays in a practice show, then gives your show back unchanged.',
			options: [],
			callback: () => send('BUGSWAT START'),
		},

		// -- Direction, Datamosh, Link ----------------------------------------
		direction: {
			name: 'Direction: forward, reverse or bounce',
			description:
				'For the selected video file cue. Reverse and bounce play a copy that Deckboy makes first. The cue shows when the copy is ready.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Direction',
					id: 'direction',
					default: 'forward',
					choices: [
						{ id: 'forward', label: 'Forward' },
						{ id: 'reverse', label: 'Reverse' },
						{ id: 'bounce', label: 'Bounce (forward, then back)' },
					],
				},
			],
			callback: async ({ options }) => withDeck(options, `DIRECTION ${choice(options.direction, 'forward')}`),
		},
		datamosh: {
			name: 'Datamosh: flip it on the selected cue',
			description: 'Turns the Datamosh look on or off for the selected cue. Each press flips it.',
			options: [deckOption],
			callback: async ({ options }) => withDeck(options, 'DATAMOSH'),
		},
		vj_link: {
			name: 'VJ Ableton Link',
			description: 'Join the Ableton Link session. The tempo and the bars then come from Link.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => send(`VJ LINK ${choice(options.state, 'on')}`),
		},

		// -- Shader cue (ISF) -------------------------------------------------
		shader_load: {
			name: 'Shader: load a .fs file',
			description:
				'Makes a shader cue from an ISF file. Give the path on the Deckboy computer. Works only when Companion runs on that computer: Deckboy refuses a file path from another one.',
			options: [{ type: 'textinput', label: 'Path to the .fs file', id: 'path', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const path = required(options.path, 'Shader file')
				if (path) send(`SHADER LOAD ${path}`)
			},
		},
		shader_set: {
			name: 'Shader: set an input',
			description:
				'For the selected shader cue. A number is just the number. A colour is #rrggbb, or r g b [a] from 0 to 1. A choice is its label. A point is x y.',
			options: [
				{ type: 'textinput', label: 'Input name', id: 'input', default: '', useVariables: true },
				{ type: 'textinput', label: 'Value', id: 'value', default: '0.5', useVariables: true },
			],
			callback: async ({ options }) => {
				const input = required(options.input, 'Shader input')
				const value = input ? required(options.value, 'Value') : ''
				if (input && value) send(`SHADER SET ${input} ${value}`)
			},
		},
		shader_lfo: {
			name: 'Shader: input LFO',
			description: 'Hand a number input of the selected shader cue to an oscillator.',
			options: [
				{ type: 'textinput', label: 'Input name', id: 'input', default: '', useVariables: true },
				lfoSettingOption(),
				{ type: 'textinput', label: 'Value (blank for on/off)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const input = required(options.input, 'Shader input')
				const value = String(options.value ?? '').trim()
				if (input) send(`SHADER LFO ${input} ${choice(options.what, 'on')}${value ? ' ' + value : ''}`)
			},
		},

		// -- Lumia ------------------------------------------------------------
		lumia_set: {
			name: 'Lumia: set a control',
			description:
				'For the selected Lumia cue. Sliders take 0 to 100. Mirrors take 0 to 12. Palette takes 0 to 5 or a name. Mode takes 0 to 2 or a name. Top/bottom and Listens take on or off.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'flow',
					choices: LUMIA_CONTROLS.map((id) => ({ id, label: LUMIA_LABELS[id] ?? id[0].toUpperCase() + id.slice(1) })),
				},
				{ type: 'textinput', label: 'Value', id: 'value', default: '50', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = required(options.value, 'Lumia value')
				if (value) send(`LUMIA ${choice(options.control, 'flow')} ${value}`)
			},
		},
		lumia_lfo: {
			name: 'Lumia: control LFO',
			description: 'Hand a slider of the selected Lumia cue to an oscillator.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'flow',
					choices: LUMIA_CONTROLS.filter((id) => !LUMIA_NO_LFO.includes(id)).map((id) => ({
						id,
						label: LUMIA_LABELS[id] ?? id[0].toUpperCase() + id.slice(1),
					})),
				},
				lfoSettingOption(),
				{ type: 'textinput', label: 'Value (blank for on/off)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = String(options.value ?? '').trim()
				send(`LUMIA LFO ${choice(options.control, 'flow')} ${choice(options.what, 'on')}${value ? ' ' + value : ''}`)
			},
		},

		// -- Illusion ---------------------------------------------------------
		style_switch: {
			name: 'Layer style: on or off',
			description: 'A style on the selected picture cue (video included).',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Style',
					id: 'kind',
					default: 'border',
					choices: named(STYLE_KINDS),
				},
				onOffOption(),
			],
			callback: async ({ options }) => send(`STYLE ${choice(options.kind, 'border')} ${choice(options.state, 'on')}`),
		},
		style_set: {
			name: 'Layer style: set a number',
			description: "Sizes are a share of the picture's short side; angle in degrees; darkness and strength 0-100.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Style',
					id: 'kind',
					default: 'shadow',
					choices: named(STYLE_KINDS),
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Setting',
					id: 'what',
					default: 'size',
					choices: named(STYLE_SETTINGS),
				},
				{ type: 'textinput', label: 'Value', id: 'value', default: '5', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = String(options.value ?? '').trim()
				if (value.length > 0) send(`STYLE ${choice(options.kind, 'shadow')} ${choice(options.what, 'size')} ${value}`)
				else self.log('warn', 'Layer style: no value given')
			},
		},
		style_colour: {
			name: 'Layer style: colour',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Which',
					id: 'which',
					default: 'border',
					choices: named(STYLE_COLOURS),
				},
				{ type: 'textinput', label: 'Colour (#rrggbb)', id: 'colour', default: '#ffffff', useVariables: true },
			],
			callback: async ({ options }) => {
				const colour = String(options.colour ?? '').trim()
				if (colour.length > 0) send(`STYLE COLOUR ${choice(options.which, 'border')} ${colour}`)
				else self.log('warn', 'Layer style colour: no colour given')
			},
		},
		style_clear: simple('Layer style: clear all styles', 'STYLE CLEAR'),
		wiggle: {
			name: 'Wiggle (bob and tilt the selected picture)',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Toggle' },
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: async ({ options }) => send(`WIGGLE ${choice(options.state, 'toggle').toUpperCase()}`),
		},
		geometry_spin: {
			name: 'Rotation: spin',
			description: "The selected cue's rotation oscillator turns it round and round, one whole turn each cycle.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Way',
					id: 'way',
					default: 'right',
					choices: [
						{ id: 'right', label: 'Right' },
						{ id: 'left', label: 'Left' },
					],
				},
			],
			callback: async ({ options }) => send(`GEOLFO ROTATION SPIN ${choice(options.way, 'right').toUpperCase()}`),
		},
		pro_player: {
			name: 'Pro Player: a player',
			description: "The Pro Player layout's PREVIEW or PROGRAM player. Speed takes 0.0001 to 10.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Player',
					id: 'player',
					default: 'preview',
					choices: [
						{ id: 'preview', label: 'Preview' },
						{ id: 'program', label: 'Program' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Action',
					id: 'action',
					default: 'play',
					choices: [
						{ id: 'play', label: 'Play' },
						{ id: 'pause', label: 'Pause' },
						{ id: 'start', label: 'Go to IN' },
						{ id: 'end', label: 'Go to OUT' },
						{ id: 'step', label: 'Frame step' },
						{ id: 'speed', label: 'Speed (value)' },
						{ id: 'seek', label: 'Seek (seconds)' },
						{ id: 'in', label: 'Set IN (preview)' },
						{ id: 'out', label: 'Set OUT (preview)' },
					],
				},
				{ type: 'textinput', label: 'Value (speed or seconds)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const action = choice(options.action, 'play')
				const value = String(options.value ?? '').trim()
				if ((action === 'SPEED' || action === 'SEEK') && value.length === 0) {
					self.log('warn', `Pro Player ${action}: no value given`)
					return
				}
				send(
					`PROPLAYER ${choice(options.player, 'preview')} ${action}${value && (action === 'SPEED' || action === 'SEEK') ? ' ' + value : ''}`,
				)
			},
		},
		illusion_set: {
			name: 'Illusion: set a control',
			description:
				'For the selected Illusion cue. Shape: drift, ouchi, cafe, vanish, grid or dancer. Form: leaf, petal, scale or ring. Flow: turn, out, in or wave. Palette: classic, theme or hues. Flip: on or off. Hue1, Hue2 and Rotation take 0 to 360; the rest take 0 to 100.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'shape',
					choices: ILLUSION_CONTROLS.map((id) => ({ id, label: id[0].toUpperCase() + id.slice(1) })),
				},
				{ type: 'textinput', label: 'Value', id: 'value', default: 'drift', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = String(options.value ?? '').trim()
				if (value.length > 0) send(`ILLUSION ${choice(options.control, 'shape')} ${value}`)
			},
		},
		illusion_lfo: {
			name: 'Illusion: control LFO',
			description: 'Hand a slider of the selected Illusion cue to an oscillator.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'speed',
					choices: ILLUSION_CONTROLS.filter((id) => !ILLUSION_NO_LFO.includes(id)).map((id) => ({
						id,
						label: id[0].toUpperCase() + id.slice(1),
					})),
				},
				lfoSettingOption(),
				{ type: 'textinput', label: 'Value (blank for on/off)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = String(options.value ?? '').trim()
				send(
					`ILLUSION LFO ${choice(options.control, 'speed')} ${choice(options.what, 'on')}${value ? ' ' + value : ''}`,
				)
			},
		},

		// -- Neon Drift ---------------------------------------------------------
		neondrift_add: {
			name: 'Neon Drift: add a cue',
			description:
				'Adds a Neon Drift cue to the focused playlist: a flight in 3D through neon space, flat or 360. Needs the Deckboy release that adds Neon Drift.',
			options: [],
			callback: async () => send('PATTERN ADD neondrift'),
		},
		neondrift_view: {
			name: 'Neon Drift: flat or 360',
			description:
				'For the selected Neon Drift cue. Flat looks through a lens; 360 puts the whole sphere round the camera on one frame (equirectangular), for domes, VR and 360 players.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'View',
					id: 'view',
					default: 'flat',
					choices: [
						{ id: 'flat', label: 'Flat' },
						{ id: '360', label: '360' },
					],
				},
			],
			callback: async ({ options }) => send(`NEONDRIFT VIEW ${choice(options.view, 'flat')}`),
		},
		neondrift_set: {
			name: 'Neon Drift: set a control',
			description:
				'For the selected Neon Drift cue. Look takes 0 to 360 degrees (0 ahead, 180 behind); the rest take 0 to 100.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'speed',
					choices: NEONDRIFT_SLIDERS.map(([id, label]) => ({ id, label })),
				},
				{ type: 'textinput', label: 'Value', id: 'value', default: '50', useVariables: true },
			],
			callback: async ({ options }) => {
				const control = choice(options.control, 'speed')
				const value = number(String(options.value ?? '').trim(), 'Neon Drift value')
				if (value === null) return
				const top = control === 'LOOK' ? 360 : 100
				if (value < 0 || value > top) {
					self.log('warn', `Neon Drift ${control.toLowerCase()} ${value} is not 0 to ${top} — nothing sent`)
					return
				}
				send(`NEONDRIFT ${control} ${value}`)
			},
		},
		neondrift_palette: {
			name: 'Neon Drift: colour set',
			description:
				'For the selected Neon Drift cue: which colours things glow in. "Yours" uses its seven own colours (Neon Drift: one of your colours).',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Colours',
					id: 'palette',
					default: 'club',
					choices: ['club', 'ice', 'sunset', 'acid', 'mono', 'candy', 'yours'].map((id) => ({
						id,
						label: id[0].toUpperCase() + id.slice(1),
					})),
				},
			],
			callback: async ({ options }) => send(`NEONDRIFT PALETTE ${choice(options.palette, 'club')}`),
		},
		neondrift_paint: {
			name: 'Neon Drift: one of your colours',
			description:
				'For the selected Neon Drift cue: sets one of its seven own colours (a hex like #ff8800, three numbers, or a name). They show when the colour set is "yours".',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Which colour',
					id: 'slot',
					default: '1',
					choices: ['1', '2', '3', '4', '5', '6', '7'].map((id) => ({ id, label: `Colour ${id}` })),
				},
				{ type: 'textinput', label: 'Colour', id: 'colour', default: '#ff33d2', useVariables: true },
			],
			callback: async ({ options }) => {
				const colour = required(options.colour, 'Neon Drift colour')
				if (colour) send(`NEONDRIFT PAINT ${choice(options.slot, '1')} ${colour}`)
			},
		},
		neondrift_objects: {
			name: 'Neon Drift: object set',
			description:
				'For the selected Neon Drift cue: which things fly past. "Yours" is only your picture, logo and models.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Objects',
					id: 'objects',
					default: 'everything',
					choices: ['everything', 'shapes', 'lights', 'toys', 'yours'].map((id) => ({
						id,
						label: id[0].toUpperCase() + id.slice(1),
					})),
				},
			],
			callback: async ({ options }) => send(`NEONDRIFT OBJECTS ${choice(options.objects, 'everything')}`),
		},
		neondrift_mix: {
			name: 'Neon Drift: how many of one kind',
			description:
				'For the selected Neon Drift cue: how many of one kind of thing fly past. 0 none, 50 as built, 100 twice as many.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Kind',
					id: 'kind',
					default: 'cubes',
					choices: NEONDRIFT_KINDS.map((id) => ({ id, label: id[0].toUpperCase() + id.slice(1) })),
				},
				{ type: 'textinput', label: 'Amount (0-100)', id: 'value', default: '50', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = number(String(options.value ?? '').trim(), 'Neon Drift amount')
				if (value === null) return
				if (value < 0 || value > 100) {
					self.log('warn', `Neon Drift amount ${value} is not 0 to 100 — nothing sent`)
					return
				}
				send(`NEONDRIFT MIX ${choice(options.kind, 'cubes')} ${value}`)
			},
		},
		neondrift_picture_on: {
			name: 'Neon Drift: where your picture shows',
			description:
				'For the selected Neon Drift cue: your picture or clip on its own panels only, or on the cubes\' screens, the lanterns\' panes and the ribbons too.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Picture on',
					id: 'on',
					default: 'screens',
					choices: [
						{ id: 'panels', label: 'Its own panels' },
						{ id: 'screens', label: '+ cube screens' },
						{ id: 'lanterns', label: '+ lantern panes' },
						{ id: 'ribbons', label: '+ ribbons' },
					],
				},
			],
			callback: async ({ options }) => send(`NEONDRIFT PICTUREON ${choice(options.on, 'screens')}`),
		},
		neondrift_file: {
			name: 'Neon Drift: your picture, logo or model',
			description:
				'For the selected Neon Drift cue. Give the path on the Deckboy computer: a picture or clip, a logo, or a 3D model (OBJ, STL, glTF, GLB). Works only when Companion runs on that computer: Deckboy refuses a file path from another one. Clearing works from anywhere.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'What',
					id: 'what',
					default: 'picture',
					choices: [
						{ id: 'picture', label: 'Set the picture or clip' },
						{ id: 'logo', label: 'Set the logo' },
						{ id: 'model', label: 'Add a model' },
						{ id: 'picture_none', label: 'Clear the picture' },
						{ id: 'logo_none', label: 'Clear the logo' },
						{ id: 'model_off', label: 'Take the last model off' },
						{ id: 'model_clear', label: 'Take all models off' },
					],
				},
				{ type: 'textinput', label: 'Path (to set or add)', id: 'path', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const what = String(options.what ?? 'picture')
				if (what === 'picture_none') return send('NEONDRIFT PICTURE NONE')
				if (what === 'logo_none') return send('NEONDRIFT LOGO NONE')
				if (what === 'model_off') return send('NEONDRIFT MODEL OFF')
				if (what === 'model_clear') return send('NEONDRIFT MODEL CLEAR')
				const path = required(options.path, 'Neon Drift file')
				if (!path) return
				if (what === 'model') send(`NEONDRIFT MODEL ADD ${path}`)
				else send(`NEONDRIFT ${what === 'logo' ? 'LOGO' : 'PICTURE'} ${path}`)
			},
		},
		// -- Sutekh Time Tunneller (Deckboy 0.99.436) -------------------------
		sutekh_add: {
			name: 'Sutekh Time Tunneller: add a cue',
			description:
				'Adds a Sutekh Time Tunneller cue to the focused playlist: a video synthesiser that travels through 29 machines of video synthesis, 1962 to 2026. Needs Deckboy 0.99.436 or later.',
			options: [],
			callback: async () => send('PATTERN ADD sutekh'),
		},
		sutekh_machine: {
			name: 'Sutekh Time Tunneller: go to a machine',
			description:
				'For the selected Sutekh cue. Machine sends it there (it glides, by Glide); From and To set the first and last machine a journey visits.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Set',
					id: 'which',
					default: 'machine',
					choices: [
						{ id: 'machine', label: 'Machine (go there)' },
						{ id: 'from', label: 'From (journey starts)' },
						{ id: 'to', label: 'To (journey ends)' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Machine',
					id: 'machine',
					default: '1',
					choices: SUTEKH_MACHINE_CHOICES,
				},
			],
			callback: async ({ options }) => {
				const n = number(options.machine, 'Sutekh machine', { integer: true })
				if (n === null) return
				if (n < 1 || n > SUTEKH_MACHINES.length) {
					self.log('warn', `Sutekh machine ${n} is not 1 to ${SUTEKH_MACHINES.length} — nothing sent`)
					return
				}
				send(`SUTEKH ${choice(options.which, 'machine')} ${n}`)
			},
		},
		sutekh_set: {
			name: 'Sutekh Time Tunneller: set a control',
			description:
				'For the selected Sutekh cue. Each control takes 0 to 100. Travel above 0 sends it from machine to machine by itself; Linger is how long it stays at each; Glide is how long a change of machine takes.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'travel',
					choices: SUTEKH_SLIDERS.map(([id, label]) => ({ id, label })),
				},
				{ type: 'textinput', label: 'Value (0 to 100)', id: 'value', default: '50', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = number(String(options.value ?? '').trim(), 'Sutekh value')
				if (value === null) return
				if (value < 0 || value > 100) {
					self.log('warn', `Sutekh value ${value} is not 0 to 100 — nothing sent`)
					return
				}
				send(`SUTEKH ${choice(options.control, 'travel')} ${value}`)
			},
		},
		sutekh_machine_set: {
			name: "Sutekh Time Tunneller: set one machine's own control",
			description:
				"For the selected Sutekh cue: one control of one machine, 0 to 100, 50 being the machine as built. The control by its name in the desk's MACHINE section (e.g. glow, line count, feedback zoom); Deckboy's SUTEKH KNOBS lists a machine's. Needs Deckboy 0.99.437 or later.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Machine',
					id: 'machine',
					default: '11',
					choices: SUTEKH_MACHINE_CHOICES,
				},
				{
					type: 'textinput',
					label: 'Control (as the desk names it)',
					id: 'control',
					default: 'glow',
					useVariables: true,
				},
				{ type: 'textinput', label: 'Value (0 to 100; 50 as built)', id: 'value', default: '50', useVariables: true },
			],
			callback: async ({ options }) => {
				const n = number(options.machine, 'Sutekh machine', { integer: true })
				if (n === null) return
				if (n < 1 || n > SUTEKH_MACHINES.length) {
					self.log('warn', `Sutekh machine ${n} is not 1 to ${SUTEKH_MACHINES.length} — nothing sent`)
					return
				}
				const control = String(options.control ?? '')
					.trim()
					.replace(/\s+/g, ' ')
				if (!control || !/^[A-Za-z][A-Za-z /-]*$/.test(control)) {
					self.log('warn', `Sutekh control "${control}" is not a control's name — nothing sent`)
					return
				}
				const value = number(String(options.value ?? '').trim(), 'Sutekh value')
				if (value === null) return
				if (value < 0 || value > 100) {
					self.log('warn', `Sutekh value ${value} is not 0 to 100 — nothing sent`)
					return
				}
				send(`SUTEKH SET ${n} ${control} ${value}`)
			},
		},
		sutekh_machine_lfo: {
			name: "Sutekh Time Tunneller: one machine's control LFO",
			description:
				"For the selected Sutekh cue: hand one control of one machine to an oscillator. The control by its name in the desk's MACHINE section. Needs the Deckboy version after 0.99.437.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Machine',
					id: 'machine',
					default: '11',
					choices: SUTEKH_MACHINE_CHOICES,
				},
				{ type: 'textinput', label: 'Control (as the desk names it)', id: 'control', default: 'glow', useVariables: true },
				lfoSettingOption(),
				{ type: 'textinput', label: 'Value (blank for on/off)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const n = number(options.machine, 'Sutekh machine', { integer: true })
				if (n === null) return
				if (n < 1 || n > SUTEKH_MACHINES.length) {
					self.log('warn', `Sutekh machine ${n} is not 1 to ${SUTEKH_MACHINES.length} — nothing sent`)
					return
				}
				const control = required(options.control, 'Sutekh control').replace(/\s+/g, ' ')
				if (!control) return
				const value = String(options.value ?? '').trim()
				send(`SUTEKH LFO ${n} ${control} ${choice(options.what, 'on')}${value ? ' ' + value : ''}`)
			},
		},
		sutekh_machine_reset: {
			name: 'Sutekh Time Tunneller: reset a machine',
			description:
				'For the selected Sutekh cue: every control of one machine, or of all of them, back to as built. Needs Deckboy 0.99.437 or later.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Machine',
					id: 'machine',
					default: 'all',
					choices: [{ id: 'all', label: 'Every machine' }, ...SUTEKH_MACHINE_CHOICES],
				},
			],
			callback: async ({ options }) => {
				const which = String(options.machine ?? 'all')
				if (which !== 'all') {
					const n = number(which, 'Sutekh machine', { integer: true })
					if (n === null) return
					if (n < 1 || n > SUTEKH_MACHINES.length) {
						self.log('warn', `Sutekh machine ${n} is not 1 to ${SUTEKH_MACHINES.length} — nothing sent`)
						return
					}
					send(`SUTEKH RESET ${n}`)
					return
				}
				send('SUTEKH RESET ALL')
			},
		},
		sutekh_bounce: {
			name: 'Sutekh Time Tunneller: there and back',
			description:
				'For the selected Sutekh cue, while it travels: On goes back the way it came; Off goes round again from the first machine.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'There and back',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: async ({ options }) => send(`SUTEKH BOUNCE ${choice(options.state, 'on')}`),
		},
		sutekh_detail: {
			name: 'Sutekh Time Tunneller: detail',
			description: 'For the selected Sutekh cue. Finer costs more of the computer.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Detail',
					id: 'detail',
					default: 'normal',
					choices: [
						{ id: 'coarse', label: 'Coarse' },
						{ id: 'normal', label: 'Normal' },
						{ id: 'fine', label: 'Fine' },
					],
				},
			],
			callback: async ({ options }) => send(`SUTEKH DETAIL ${choice(options.detail, 'normal')}`),
		},
		sutekh_lfo: {
			name: 'Sutekh Time Tunneller: control LFO',
			description: 'Hand Machine or a slider of the selected Sutekh cue to an oscillator.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'machine',
					choices: [{ id: 'machine', label: 'Machine' }, ...SUTEKH_SLIDERS.map(([id, label]) => ({ id, label }))],
				},
				lfoSettingOption(),
				{ type: 'textinput', label: 'Value (blank for on/off)', id: 'value', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const value = String(options.value ?? '').trim()
				send(
					`SUTEKH LFO ${choice(options.control, 'machine')} ${choice(options.what, 'on')}${value ? ' ' + value : ''}`,
				)
			},
		},

		// -- Swirl ------------------------------------------------------------
		swirl_mode: {
			name: 'Swirl: mode',
			description:
				'For the selected Swirl cue. Strata has cut-out layers in 3D, flown through. Paint is thick marbled colour that twists into the eye. Echo is a trail of torn rings falling into the eye. Strata and Paint need Deckboy 0.99.436 or later, Echo the version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Mode',
					id: 'mode',
					default: '1',
					choices: [
						{ id: '0', label: 'Swirl' },
						{ id: '1', label: 'Strata' },
						{ id: '2', label: 'Paint' },
						{ id: '3', label: 'Echo' },
					],
				},
			],
			callback: async ({ options }) => {
				const mode = number(options.mode, 'Swirl mode', { integer: true })
				if (mode !== null && mode >= 0 && mode <= 3) send(`SWIRL MODE ${mode}`)
			},
		},
		swirl_palette: {
			name: 'Swirl: palette',
			description: 'For the selected Swirl cue.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Palette',
					id: 'palette',
					default: '0',
					choices: [
						{ id: '0', label: 'Classic' },
						{ id: '1', label: 'Fire' },
						{ id: '2', label: 'Ice' },
						{ id: '3', label: 'Neon' },
						{ id: '4', label: 'Mono' },
					],
				},
			],
			callback: async ({ options }) => {
				const palette = number(options.palette, 'Swirl palette', { integer: true })
				if (palette !== null && palette >= 0 && palette <= 4) send(`SWIRL PALETTE ${palette}`)
			},
		},
		swirl_set: {
			name: 'Swirl: set a control',
			description: 'For the selected Swirl cue. Each control has its own range, given in its name.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Control',
					id: 'control',
					default: 'speed',
					choices: Object.entries(SWIRL_NUMBERS).map(([id, [label]]) => ({ id, label })),
				},
				{ type: 'textinput', label: 'Value', id: 'value', default: '1', useVariables: true },
			],
			callback: async ({ options }) => {
				const id = String(options.control ?? 'speed')
				const spec = SWIRL_NUMBERS[id]
				if (!spec) return
				const [label, lo, hi, whole] = spec
				const value = number(String(options.value ?? '').trim(), `Swirl ${id}`)
				if (value === null) return
				if (value < lo || value > hi || (whole && !Number.isInteger(value))) {
					self.log('warn', `Swirl ${label}: ${value} is out of range — nothing sent`)
					return
				}
				send(`SWIRL ${id.toUpperCase()} ${value}`)
			},
		},

		// -- Voice ------------------------------------------------------------
		voice_say: {
			name: 'Voice: say this text',
			description: 'The selected Voice cue says this text. With no Voice cue selected, Deckboy makes one.',
			options: [{ type: 'textinput', label: 'Text', id: 'text', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const text = required(options.text, 'Words to say')
				if (text) send(`VOICE SAY ${text}`)
			},
		},
		voice_character: {
			name: 'Voice: character',
			description: 'Use the name of a character, or CUSTOM. Deckboy lists the names if it does not know yours.',
			options: [
				{ type: 'textinput', label: 'Character name or CUSTOM', id: 'name', default: 'CUSTOM', useVariables: true },
			],
			callback: async ({ options }) => {
				const name = required(options.name, 'Character')
				if (name) send(`VOICE CHARACTER ${name}`)
			},
		},
		voice_mode: {
			name: 'Voice: words or sounds',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Mode',
					id: 'mode',
					default: 'words',
					choices: [
						{ id: 'words', label: 'Words' },
						{ id: 'sounds', label: 'Sounds' },
					],
				},
			],
			callback: ({ options }) => send(`VOICE MODE ${choice(options.mode, 'words')}`),
		},
		voice_shape: {
			name: 'Voice: pitch, size or breath (CUSTOM character)',
			description: 'Pitch takes 50 to 400 Hz. Size takes 0.8 to 1.25. Breath takes 0 to 100.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Setting',
					id: 'what',
					default: 'pitch',
					choices: [
						{ id: 'pitch', label: 'Pitch (Hz)' },
						{ id: 'size', label: 'Size' },
						{ id: 'breath', label: 'Breath' },
					],
				},
				{ type: 'number', label: 'Value', id: 'value', default: 120, min: 0, max: 400, step: 0.01 },
			],
			callback: ({ options }) => {
				const value = number(options.value, 'Value')
				if (value !== null) send(`VOICE ${choice(options.what, 'pitch')} ${value}`)
			},
		},

		// -- Captions ---------------------------------------------------------
		captions_live: {
			name: 'Live captions: on / off',
			options: [onOffOption()],
			callback: ({ options }) => send(`CAPTIONS LIVE ${choice(options.state, 'on')}`),
		},
		captions_source: {
			name: 'Live captions: what they listen to',
			description: 'The audio input, a playlist, or an output. The number is used only for a playlist or an output.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Source',
					id: 'source',
					default: 'input',
					choices: [
						{ id: 'input', label: 'Audio input' },
						{ id: 'deck', label: 'Playlist' },
						{ id: 'output', label: 'Output' },
					],
				},
				{
					type: 'number',
					label: 'Playlist or output number',
					id: 'number',
					default: 1,
					min: 1,
					max: Math.max(MAX_DECKS, MAX_OUTPUTS),
					asInteger: true,
					isVisibleExpression: `$(options:source) != 'input'`,
				},
			],
			callback: ({ options }) => {
				const source = choice(options.source, 'input')
				if (source === 'INPUT') return send('CAPTIONS SOURCE INPUT')
				const which = number(options.number, 'Playlist or output number', { integer: true })
				if (which !== null) send(`CAPTIONS SOURCE ${source} ${which}`)
			},
		},
		captions_show: {
			name: 'Live captions: show on an output',
			options: [
				{ type: 'number', label: 'Output', id: 'output', default: 1, min: 1, max: MAX_OUTPUTS, asInteger: true },
				onOffOption(),
			],
			callback: ({ options }) => {
				const output = number(options.output, 'Output', { integer: true })
				if (output !== null) send(`CAPTIONS SHOW ${output} ${choice(options.state, 'on')}`)
			},
		},
		captions_layout: {
			name: 'Live captions: lines or size',
			description: 'Lines take 1 to 3. Size takes 50 to 200 (percent).',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Setting',
					id: 'what',
					default: 'lines',
					choices: [
						{ id: 'lines', label: 'Lines (1 to 3)' },
						{ id: 'size', label: 'Size (50 to 200 %)' },
					],
				},
				{ type: 'number', label: 'Value', id: 'value', default: 2, min: 1, max: 200, asInteger: true },
			],
			callback: ({ options }) => {
				const value = number(options.value, 'Value', { integer: true })
				if (value !== null) send(`CAPTIONS ${choice(options.what, 'lines')} ${value}`)
			},
		},
		captions_generate: {
			name: 'Captions: make them for the selected cue',
			description: 'Deckboy listens to the cue and writes the captions. A model name is optional.',
			options: [
				{ type: 'textinput', label: 'Model (blank for the default)', id: 'model', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const model = String(options.model ?? '').trim()
				send(`CAPTIONS GENERATE${model ? ' ' + model : ''}`)
			},
		},
		subtitles: {
			name: 'Subtitles on the live cue: on / off / toggle',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
						{ id: 'toggle', label: 'Toggle' },
					],
				},
			],
			callback: ({ options }) => send(`SUBTITLE ${choice(options.state, 'toggle')}`),
		},

		// -- Pad (the phone's X/Y pad) ---------------------------------------
		pad_set: {
			name: 'Pad: put the pad at a point',
			description: 'X and Y take 0 to 1. Y = 1 is the top. At least one control must be on the pad.',
			options: [
				padDeckOption(),
				{ type: 'number', label: 'X', id: 'x', default: 0.5, min: 0, max: 1, step: 0.01 },
				{ type: 'number', label: 'Y', id: 'y', default: 0.5, min: 0, max: 1, step: 0.01 },
			],
			callback: ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				const x = number(options.x, 'X')
				const y = number(options.y, 'Y')
				if (deck !== null && x !== null && y !== null) send(`PAD ${deck} SET ${x} ${y}`)
			},
		},
		pad_release: {
			name: 'Pad: let go',
			options: [padDeckOption()],
			callback: ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				if (deck !== null) send(`PAD ${deck} RELEASE`)
			},
		},
		pad_mode: {
			name: 'Pad: hold or latch',
			description: 'Hold: the values spring back when you let go. Latch: they stay.',
			options: [
				padDeckOption(),
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Mode',
					id: 'mode',
					default: 'hold',
					choices: [
						{ id: 'hold', label: 'Hold' },
						{ id: 'latch', label: 'Latch' },
					],
				},
			],
			callback: ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				if (deck !== null) send(`PAD ${deck} MODE ${choice(options.mode, 'hold')}`)
			},
		},
		pad_assign: {
			name: 'Pad: assign controls to a slot',
			description:
				'A control is OPACITY, FX<n>.AMOUNT, FX<n>.A to FX<n>.F, or NUM.<name> (for example NUM.lumia.flow). Use an existing slot, or the next free one.',
			options: [
				padDeckOption(),
				{ type: 'number', label: 'Slot', id: 'slot', default: 1, min: 1, max: 16, asInteger: true },
				{ type: 'textinput', label: 'X control', id: 'x', default: 'OPACITY', useVariables: true },
				{ type: 'textinput', label: 'Y control', id: 'y', default: 'FX1.AMOUNT', useVariables: true },
			],
			callback: async ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				const slot = number(options.slot, 'Slot', { integer: true })
				const x = deck !== null && slot !== null ? required(options.x, 'Pad X control') : ''
				const y = x ? required(options.y, 'Pad Y control') : ''
				if (x && y) send(`PAD ${deck} ASSIGN ${slot} ${x} ${y}`)
			},
		},
		pad_slot: {
			name: 'Pad: slot on / off / remove',
			options: [
				padDeckOption(),
				{ type: 'number', label: 'Slot', id: 'slot', default: 1, min: 1, max: 16, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Action',
					id: 'what',
					default: 'on',
					choices: [
						{ id: 'on', label: 'Follow the pad' },
						{ id: 'off', label: 'Leave the pad' },
						{ id: 'remove', label: 'Remove the slot' },
					],
				},
			],
			callback: ({ options }) => {
				const deck = number(options.deck, 'Deck', { integer: true })
				const slot = number(options.slot, 'Slot', { integer: true })
				if (deck === null || slot === null) return
				const what = choice(options.what, 'on')
				send(what === 'REMOVE' ? `PAD ${deck} REMOVE ${slot}` : `PAD ${deck} CHIP ${slot} ${what}`)
			},
		},

		// -- Render to file (START works only on the Deckboy computer) --------
		render_control: {
			name: 'Render to file: open window / cancel',
			description:
				'Deckboy starts a render only from its own computer. From here you can open or close the Render window there, or cancel a running render.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Action',
					id: 'what',
					default: 'dialog',
					choices: [
						{ id: 'dialog', label: 'Open the Render window' },
						{ id: 'close', label: 'Close the Render window' },
						{ id: 'cancel', label: 'Cancel the running render' },
					],
				},
			],
			callback: ({ options }) => send(`RENDER ${choice(options.what, 'dialog')}`),
		},

		// -- Edge blend for a row of projectors ------------------------------
		blend_row: {
			name: 'Edge blend: a row of projectors',
			description:
				'Sets the picture area and the edge blend of a row of outputs, left to right. Each output overlaps the next by this many projector pixels.',
			options: [
				{ type: 'number', label: 'First output', id: 'first', default: 1, min: 1, max: MAX_OUTPUTS, asInteger: true },
				{
					type: 'number',
					label: 'How many outputs (2 or more)',
					id: 'count',
					default: 2,
					min: 2,
					max: MAX_OUTPUTS,
					asInteger: true,
				},
				{
					type: 'number',
					label: 'Overlap (projector pixels)',
					id: 'overlap',
					default: 200,
					min: 1,
					max: 4000,
					asInteger: true,
				},
			],
			callback: ({ options }) => {
				const first = number(options.first, 'First output', { integer: true })
				const count = number(options.count, 'How many outputs', { integer: true })
				const overlap = number(options.overlap, 'Overlap', { integer: true })
				if (first !== null && count !== null && overlap !== null) send(`VIDEO BLEND ROW ${first} ${count} ${overlap}`)
			},
		},

		// 0.99.430's remote verbs.
		surf_drop: {
			name: 'Surf: throw something in',
			description:
				'A beach thing (duck, ball, chicken, toaster, melon, cone, bottle, board, critter, surprise) or a cue by number or name, into every Surf on air.',
			options: [{ type: 'textinput', label: 'Thing or cue', id: 'what', default: 'duck', useVariables: true }],
			callback: async ({ options }) => {
				const what = String(options.what ?? '').trim()
				if (what.length > 0) send(`SURF DROP ${what}`)
			},
		},
		surf_beach: { name: 'Surf: a new beach', options: [], callback: () => send('SURF BEACH') },
		surf_clear: { name: 'Surf: clear the water', options: [], callback: () => send('SURF CLEAR') },
		surf_music: {
			name: 'Surf: music on / off',
			description: 'The selected Surf cue, else every Surf on air.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Music',
					id: 'music',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) => send(`SURF MUSIC ${options.music ?? 'on'}`),
		},
		surf_sky: {
			name: 'Surf: sky',
			description: 'The selected Surf cue, else every Surf on air.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Sky',
					id: 'sky',
					default: 'day',
					choices: [
						{ id: 'day', label: 'Day' },
						{ id: 'sunset', label: 'Sunset' },
						{ id: 'night', label: 'Night' },
					],
				},
			],
			callback: ({ options }) => send(`SURF SKY ${options.sky ?? 'day'}`),
		},
		ripple_drop: {
			name: 'Mega Ripple: drop rings',
			description: 'Drops rings into every Mega Ripple on air.',
			options: [{ type: 'number', label: 'Rings', id: 'count', default: 1, min: 1, max: 8 }],
			callback: ({ options }) => send(`RIPPLE DROP ${Math.min(8, Math.max(1, Number(options.count) || 1))}`),
		},
		// The music tracker's song and its mixer.
		tracker_song: {
			name: 'Music tracker: play / stop',
			description: "The tracker's song, or the pattern being edited, on the desk or on the playlist that carries it.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'play',
					choices: [
						{ id: 'play', label: 'Play the song' },
						{ id: 'pattern', label: 'Loop the pattern' },
						{ id: 'stop', label: 'Stop' },
					],
				},
			],
			callback: ({ options }) =>
				send(options.what === 'stop' ? 'MUSIC STOP' : options.what === 'pattern' ? 'MUSIC PLAY PATTERN' : 'MUSIC PLAY'),
		},
		tracker_channel: {
			name: 'Music tracker: mute / solo a channel',
			options: [
				{ type: 'number', label: 'Channel', id: 'channel', default: 1, min: 1, max: 10, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Mute on / off' },
						{ id: 'on', label: 'Mute' },
						{ id: 'off', label: 'Unmute' },
						{ id: 'solo', label: 'Solo; again: all' },
					],
				},
			],
			callback: ({ options }) => {
				const channel = Math.min(10, Math.max(1, Math.round(Number(options.channel) || 1)))
				if (options.what === 'solo') send(`MUSIC SOLO ${channel}`)
				else if (options.what === 'on' || options.what === 'off') send(`MUSIC MUTE ${channel} ${options.what.toUpperCase()}`)
				else send(`MUSIC MUTE ${channel}`)
			},
		},
		tracker_level: {
			name: 'Music tracker: a fader',
			description: "In the tracker's mixer: a channel (1-10), a send (S1-S4) or MASTER. -60 is off, 0 as recorded.",
			options: [
				{ type: 'textinput', label: 'Channel, send or MASTER', id: 'strip', default: '1', useVariables: true },
				{ type: 'number', label: 'dB', id: 'db', default: 0, min: -60, max: 12, step: 0.5 },
			],
			callback: async ({ options }) => {
				const strip = String(options.strip ?? '').trim().toUpperCase()
				const db = Math.min(12, Math.max(-60, Number(options.db) || 0))
				if (/^([1-9]|10|S[1-4]|MASTER)$/.test(strip)) send(`MUSIC GAIN ${strip} ${db}`)
				else self.log('warn', `"${strip}" is not a channel (1-10), a send (S1-S4) or MASTER — nothing sent`)
			},
		},
		tracker_effect: {
			name: 'Music tracker: an effect on / off',
			description: "One effect in a chain of the tracker's mixer, by its place in it. Off keeps its settings.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Chain',
					id: 'chain',
					default: 'fx',
					choices: [
						{ id: 'fx', label: 'Sound' },
						{ id: 'pic', label: 'Picture' },
					],
				},
				{ type: 'textinput', label: 'Channel, or for sound a send or MASTER', id: 'strip', default: '1', useVariables: true },
				{ type: 'number', label: 'Effect', id: 'effect', default: 1, min: 1, max: 8, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'It is',
					id: 'on',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: async ({ options }) => {
				const picture = options.chain === 'pic'
				const strip = String(options.strip ?? '').trim().toUpperCase()
				const effect = Math.min(8, Math.max(1, Math.round(Number(options.effect) || 1)))
				if (!(picture ? /^([1-9]|10)$/ : /^([1-9]|10|S[1-4]|MASTER)$/).test(strip)) {
					self.log('warn', `"${strip}" is not a strip with that chain — nothing sent`)
					return
				}
				send(`MUSIC ${picture ? 'PIC' : 'FX'} ${strip} ${effect} BYPASS ${options.on === 'off' ? 'ON' : 'OFF'}`)
			},
		},
		tracker_pan: {
			name: 'Music tracker: pan a channel',
			options: [
				{ type: 'number', label: 'Channel', id: 'channel', default: 1, min: 1, max: 10, asInteger: true },
				{ type: 'number', label: 'Pan (-100 left, 0 middle, 100 right)', id: 'pan', default: 0, min: -100, max: 100 },
			],
			callback: ({ options }) => {
				const channel = number(options.channel, 'Channel', { integer: true })
				const pan = number(options.pan, 'Pan')
				if (channel !== null && pan !== null) send(`MUSIC PAN ${channel} ${Math.min(100, Math.max(-100, pan))}`)
			},
		},
		tracker_send: {
			name: 'Music tracker: how much of a channel goes to a send',
			description: "One of the mixer's sends (an echo or a room that every channel can feed), from 0 to 100 %.",
			options: [
				{ type: 'number', label: 'Channel', id: 'channel', default: 1, min: 1, max: 10, asInteger: true },
				{ type: 'number', label: 'Send', id: 'send', default: 1, min: 1, max: 4, asInteger: true },
				{ type: 'number', label: 'Percent', id: 'value', default: 50, min: 0, max: 100 },
			],
			callback: ({ options }) => {
				const channel = number(options.channel, 'Channel', { integer: true })
				const bus = number(options.send, 'Send', { integer: true })
				const percent = number(options.value, 'Percent')
				if (channel === null || bus === null || percent === null) return
				// The tracker counts a send from 00 to 40, in hex.
				const amount = Math.round((Math.min(100, Math.max(0, percent)) * 64) / 100)
				send(`MUSIC SEND ${channel} ${bus} ${amount.toString(16).toUpperCase().padStart(2, '0')}`)
			},
		},
		tracker_view: {
			name: 'Music tracker: what the desk shows',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Show',
					id: 'view',
					default: 'mix',
					choices: [
						{ id: 'pattern', label: 'The pattern' },
						{ id: 'fx', label: 'Effects' },
						{ id: 'mix', label: 'The mixer' },
					],
				},
			],
			callback: ({ options }) => send(`MUSIC VIEW ${choice(options.view, 'mix')}`),
		},
		tracker_bpm: {
			name: "Music tracker: the song's tempo",
			options: [{ type: 'number', label: 'BPM', id: 'value', default: 125, min: 32, max: 255, asInteger: true }],
			callback: ({ options }) => {
				const bpm = number(options.value, 'BPM', { integer: true })
				if (bpm !== null) send(`MUSIC BPM ${Math.min(255, Math.max(32, bpm))}`)
			},
		},

		// ── DJ decks, turntables, scores (the version after 0.99.437) ────────
		deck_eq: {
			name: 'DJ: a playlist’s EQ band',
			description:
				'Bass, mid or treble of one playlist. Kill on / off takes a band out and, pressed again, brings it back to 0 dB. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Band',
					id: 'band',
					default: 'low',
					choices: [
						{ id: 'low', label: 'Bass' },
						{ id: 'mid', label: 'Mid' },
						{ id: 'high', label: 'Treble' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Kill on / off' },
						{ id: 'kill', label: 'Kill' },
						{ id: 'level', label: 'Set the level below' },
					],
				},
				{ type: 'number', label: 'Level (dB, -6 to +6)', id: 'db', default: 0, min: -6, max: 6, step: 1 },
			],
			callback: async ({ options }) => {
				const band = String(options.band ?? 'low')
				let value = 'KILL'
				if (options.what === 'level') {
					const db = number(options.db, 'Level')
					if (db === null) return
					value = String(Math.min(6, Math.max(-6, db)))
				} else if (options.what !== 'kill') {
					const asked = Number(options.deck ?? 0)
					const deck = asked > 0 ? asked : Number(self.state.global?.focus ?? 1)
					if (self.state.decks.get(deck)?.[`eq_${band}`] === 'kill') value = '0'
				}
				await withDeck(options, `DECKEQ ${band.toUpperCase()} ${value}`)
			},
		},
		deck_eq_flat: simple(
			'DJ: a playlist’s EQ flat',
			'DECKEQ FLAT',
			'Every band back to 0 dB, kills included. Needs the Deckboy version after 0.99.437.',
		),
		tempo: {
			name: 'DJ: a track’s tempo and sync',
			description:
				"For the selected clip or sound: find its BPM, correct it, or sync its speed (pitch kept) to the VJ tempo. Needs the Deckboy version after 0.99.437.",
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'sync',
					choices: [
						{ id: 'sync', label: 'Sync to the VJ tempo' },
						{ id: 'detect', label: 'Find its tempo' },
						{ id: 'half', label: 'Half the tempo found' },
						{ id: 'double', label: 'Double the tempo found' },
						{ id: 'set', label: 'Set the BPM below' },
					],
				},
				{ type: 'number', label: 'BPM', id: 'bpm', default: 120, min: 20, max: 400 },
			],
			callback: async ({ options }) => {
				if (options.what === 'set') {
					const bpm = number(options.bpm, 'BPM')
					if (bpm !== null) await withDeck(options, `TEMPO SET ${Math.min(400, Math.max(20, bpm))}`)
					return
				}
				await withDeck(options, `TEMPO ${choice(options.what, 'sync')}`)
			},
		},
		vj_sound: {
			name: 'VJ crossfader: what it does to the sound',
			description:
				'Off leaves both decks at full. Smooth fades one into the other at an even loudness. Cut keeps both up until the ends. Needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Sound',
					id: 'curve',
					default: 'smooth',
					choices: [
						{ id: 'off', label: 'Off' },
						{ id: 'smooth', label: 'Smooth' },
						{ id: 'cut', label: 'Cut' },
					],
				},
			],
			callback: ({ options }) => send(`VJ SOUND ${choice(options.curve, 'smooth')}`),
		},
		turntable: {
			name: 'Turntable: a deck as a record',
			description:
				'Hold and Let go want one button: Hold on its press, Let go on its release. The control record is for decks A and B, set up on the desk under NEEDLE. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'hold',
					choices: [
						{ id: 'hold', label: 'Hold the record' },
						{ id: 'release', label: 'Let go' },
						{ id: 'toggle', label: 'Turntable on / off' },
						{ id: 'on', label: 'Turntable on' },
						{ id: 'off', label: 'Turntable off' },
						{ id: 'needle_on', label: 'Follow the control record' },
						{ id: 'needle_off', label: 'Play on its own motor' },
					],
				},
			],
			callback: ({ options }) => turntableSend(options, String(options.what ?? 'hold').replace('_', ' ').toUpperCase()),
		},
		turntable_nudge: {
			name: 'Turntable: nudge',
			description: 'Push the record on or hold it back a little, as a finger on its edge does. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{ type: 'number', label: 'Turns (minus is back)', id: 'turns', default: 0.02, min: -1, max: 1, step: 0.01 },
			],
			callback: ({ options }) => {
				const turns = number(options.turns, 'Turns')
				if (turns !== null) turntableSend(options, `NUDGE ${Math.min(1, Math.max(-1, turns))}`)
			},
		},
		turntable_look: {
			name: 'Turntable: the record’s look',
			description: 'One of the ready-made pressings. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Pressing',
					id: 'pressing',
					default: 'classic',
					choices: named(PRESSINGS),
				},
			],
			callback: ({ options }) => turntableSend(options, `PRESSING ${String(options.pressing ?? 'classic')}`),
		},
		score_set: {
			name: 'Scores: set a field by hand',
			description:
				'What {{Home Score}} and the like say in lower thirds and text cues, over what the scoreboard sends. Needs the Deckboy version after 0.99.437.',
			options: [
				{ type: 'textinput', label: 'Field, e.g. Home Score', id: 'field', default: 'Home Score', useVariables: true },
				{ type: 'textinput', label: 'Value', id: 'value', default: '0', useVariables: true },
			],
			callback: async ({ options }) => {
				// The field goes as one word; Deckboy matches HomeScore to {{Home Score}}.
				const field = required(options.field, 'Field').replace(/\s+/g, '')
				if (field) send(`SCOREFEED SET ${field} ${String(options.value ?? '').trim()}`.trim())
			},
		},
		score_clear: {
			name: 'Scores: back to the scoreboard',
			description: 'Forgets every field set by hand. Needs the Deckboy version after 0.99.437.',
			options: [],
			callback: () => send('SCOREFEED CLEAR'),
		},
		upscale: {
			name: 'AI upscale the selected clip',
			description:
				'A sharper, bigger copy, made in the encoder queue; it arrives as a new cue after the clip. Needs Real-ESRGAN on the Deckboy computer and the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'How much bigger',
					id: 'scale',
					default: '2',
					choices: [
						{ id: '2', label: '2 times' },
						{ id: '3', label: '3 times' },
						{ id: '4', label: '4 times' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'For',
					id: 'model',
					default: 'general',
					choices: [
						{ id: 'general', label: 'Camera pictures' },
						{ id: 'animation', label: 'Animation' },
					],
				},
			],
			callback: async ({ options }) => {
				const scale = ['2', '3', '4'].includes(String(options.scale)) ? options.scale : '2'
				await withDeck(options, `UPSCALE ${scale} ${choice(options.model, 'general')}`)
			},
		},
		encode_convert: {
			name: 'Encoder: convert clips',
			description:
				"Queues the selected cues, or every clip this computer can't play smoothly, with the settings on the Encoder page. A cue on air changes to its copy once it is off.",
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Which',
					id: 'which',
					default: 'selected',
					choices: [
						{ id: 'selected', label: 'The selected cues' },
						{ id: 'all', label: 'Every clip that needs it' },
					],
				},
			],
			callback: async ({ options }) => {
				if (options.which === 'all') send('ENCODEALL')
				else await withDeck(options, 'ENCODE')
			},
		},
		encode_goal: {
			name: 'Encoder: what the copies are for',
			description: 'The first row of the Encoder page. Needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'For',
					id: 'goal',
					default: 'play',
					choices: [
						{ id: 'play', label: 'Playing smoothly' },
						{ id: 'alpha', label: 'Keeping transparency' },
						{ id: 'scratch', label: 'Jumping and reverse' },
						{ id: 'editor', label: 'Sending to an editor' },
						{ id: 'small', label: 'A small file' },
						{ id: 'sound', label: 'Sound only' },
					],
				},
			],
			callback: ({ options }) => send(`ENCODEGOAL ${String(options.goal ?? 'play')}`),
		},
		encode_preset: {
			name: 'Encoder: use a preset',
			description: 'One of your own from the Encoder page (the Deckboy version after 0.99.437), or delivery, proxy, match or datamosh.',
			options: [{ type: 'textinput', label: 'Preset name', id: 'name', default: 'delivery', useVariables: true }],
			callback: ({ options }) => {
				const name = required(options.name, 'Preset name')
				if (name) send(`ENCODEPRESET ${name}`)
			},
		},
		encode_queue: {
			name: 'Encoder: the queue',
			description: 'Cancel needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'pause',
					choices: [
						{ id: 'pause', label: 'Pause, or go on' },
						{ id: 'cancel', label: 'Cancel every job' },
					],
				},
			],
			callback: ({ options }) => send(options.what === 'cancel' ? 'ENCODECANCEL' : 'ENCODEPAUSE'),
		},
		encode_back: {
			name: 'Encoder: back to the original file',
			description:
				'The selected cues play the files they had before the encoder. Not while they are on air. Needs the Deckboy version after 0.99.437.',
			options: [deckOption],
			callback: ({ options }) => withDeck(options, 'ENCODEBACK'),
		},
		room_place: {
			name: 'Room: move a sound there',
			description:
				'Places the sound on a deck in the room its named outputs make, at once or gliding there. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{ type: 'number', label: 'Left to right (-100 to 100)', id: 'x', default: 0, min: -100, max: 100 },
				{ type: 'number', label: 'Back to stage (-100 to 100)', id: 'y', default: 100, min: -100, max: 100 },
				{ type: 'number', label: 'Seconds to get there (0 is at once)', id: 'seconds', default: 2, min: 0, max: 3600, step: 0.1 },
			],
			callback: ({ options }) => {
				const x = number(options.x, 'Left to right')
				const y = number(options.y, 'Back to stage')
				const seconds = number(options.seconds ?? 0, 'Seconds')
				if (x === null || y === null || seconds === null) return
				roomSend(options, `AT ${x} ${y}${seconds > 0 ? ` ${seconds}` : ''}`)
			},
		},
		room_spread: {
			name: 'Room: how wide a sound is',
			description: '0 is a point, 100 fills a side of the room. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{ type: 'number', label: 'Spread (0 to 100)', id: 'spread', default: 0, min: 0, max: 100 },
			],
			callback: ({ options }) => {
				const spread = number(options.spread, 'Spread')
				if (spread !== null) roomSend(options, `SPREAD ${Math.min(100, Math.max(0, spread))}`)
			},
		},
		room_state: {
			name: 'Room: on, off, or stop a glide',
			description: 'Off sends the sound to its deck’s own outputs again. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'what',
					default: 'on',
					choices: [
						{ id: 'on', label: 'Place it in the room' },
						{ id: 'off', label: 'Take it out of the room' },
						{ id: 'stop', label: 'Stop a glide where it is' },
					],
				},
			],
			callback: ({ options }) => roomSend(options, choice(options.what, 'on')),
		},
		live_upscale: {
			name: 'Live upscale the selected clip',
			description:
				'The graphics card sharpens the clip as it plays, where an output draws it bigger than its own size. Windows with an NVIDIA RTX or Intel Xe card. Needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'on',
					choices: [
						{ id: 'on', label: 'On' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: async ({ options }) => {
				await withDeck(options, `LIVEUPSCALE ${choice(options.state, 'on')}`)
			},
		},
		routing_map: {
			name: 'Routing map',
			description: 'Where every playlist and output goes, over the desk’s monitor. Needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'state',
					default: 'toggle',
					choices: [
						{ id: 'toggle', label: 'Toggle' },
						{ id: 'open', label: 'Open' },
						{ id: 'close', label: 'Close' },
					],
				},
			],
			callback: ({ options }) => send(`ROUTES ${choice(options.state, 'toggle')}`),
		},
		output_scopes: {
			name: 'Scopes screen: its panel',
			description:
				'For the focused output while it shows SCOPES: one panel filling it, or the same as the desk. Needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Panel',
					id: 'panel',
					default: 'desk',
					choices: [
						{ id: 'desk', label: 'As the desk' },
						{ id: 'waveform', label: 'Waveform' },
						{ id: 'parade', label: 'Parade' },
						{ id: 'vector', label: 'Vectorscope' },
						{ id: 'diamond', label: 'Diamond' },
						{ id: 'histogram', label: 'Histogram' },
						{ id: 'falsecolour', label: 'False colour' },
					],
				},
			],
			callback: ({ options }) => send(`OUTPUT SCOPES ${choice(options.panel, 'desk')}`),
		},
		end_action: {
			name: 'End action of the selected cue',
			description:
				'What the cue does at its end. Goto takes the cue below: its number, id or part of its name. Goto needs the Deckboy version after 0.99.437.',
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'At its end',
					id: 'action',
					default: 'next',
					choices: [
						{ id: 'inherit', label: 'As the playlist says' },
						{ id: 'stop', label: 'Stop' },
						{ id: 'loop', label: 'Loop' },
						{ id: 'hold', label: 'Hold the last picture' },
						{ id: 'next', label: 'Next cue' },
						{ id: 'goto', label: 'Goto the cue below' },
					],
				},
				{ type: 'textinput', label: 'Goto cue (number, id or name)', id: 'target', default: '', useVariables: true },
			],
			callback: async ({ options }) => {
				const action = choice(options.action, 'next')
				const target = action === 'GOTO' ? required(options.target, 'Goto cue') : ''
				if (action === 'GOTO' && !target) return
				await withDeck(options, `ENDACTION ${action}${target ? ` ${target}` : ''}`)
			},
		},
		face: {
			name: 'The little companion',
			description: 'What the desk’s face does. Quiet stops it talking during a show. Needs the Deckboy version after 0.99.437.',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Set',
					id: 'what',
					default: 'talk_quiet',
					choices: [
						{ id: 'talk_quiet', label: 'Quiet' },
						{ id: 'talk_tips', label: 'Says tips' },
						{ id: 'talk_yours', label: 'Says your lines' },
						{ id: 'talk_both', label: 'Says both' },
						{ id: 'moods_on', label: 'Moods on' },
						{ id: 'moods_off', label: 'Moods off' },
						{ id: 'pokes_on', label: 'Can be poked' },
						{ id: 'pokes_off', label: 'Cannot be poked' },
						{ id: 'stars_on', label: 'Stars on' },
						{ id: 'stars_off', label: 'Stars off' },
					],
				},
			],
			callback: ({ options }) => send(`FACE ${choice(options.what, 'talk_quiet').replace('_', ' ')}`),
		},
		// Deckboy 0.99.432: each output its own transition, the monitor's
		// output, group cues, the spoken countdown, crew pages and INFO.
		output_transition: {
			name: 'Output: its own transition',
			description:
				"PLAYLIST'S takes the take's transition; CUT or a style with a time wins on that output. Selects the output first.",
			options: [
				{ type: 'number', label: 'Output', id: 'output', default: 1, min: 1, max: 16, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Transition',
					id: 'mode',
					default: 'playlist',
					choices: [
						{ id: 'playlist', label: "Playlist's" },
						{ id: 'cut', label: 'Cut' },
						{ id: 'crossfade', label: 'Dissolve' },
						{ id: 'dipblack', label: 'Dip to black' },
						{ id: 'dipwhite', label: 'Dip to white' },
					],
				},
				{
					type: 'number',
					label: 'Seconds (dissolves and dips)',
					id: 'seconds',
					default: 1,
					min: 0,
					max: 10,
					step: 0.1,
				},
			],
			callback: async ({ options }) => {
				const output = Math.max(1, Math.round(Number(options.output) || 1))
				const mode = String(options.mode ?? 'playlist')
				send(`OUTPUT SELECT ${output}`)
				if (mode === 'playlist' || mode === 'cut') send(`OUTPUT TRANSITION ${mode.toUpperCase()}`)
				else send(`OUTPUT TRANSITION ${mode.toUpperCase()} ${Math.min(10, Math.max(0, Number(options.seconds) || 0))}`)
			},
		},
		output_no_screen: {
			name: 'Output: no screen (feeds only)',
			description:
				'An output with no window on any display: it only feeds NDI, Spout, DeckLink or ST 2110, at its own size and rate. Or put it on a screen again.',
			options: [
				{ type: 'number', label: 'Output', id: 'output', default: 1, min: 1, max: 16, asInteger: true },
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Screen',
					id: 'mode',
					default: 'none',
					choices: [
						{ id: 'none', label: 'No screen (feeds only)' },
						{ id: 'screen', label: 'On a screen (display below)' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Size (no screen)',
					id: 'size',
					default: '1920x1080',
					choices: [
						{ id: 'keep', label: 'Keep' },
						{ id: '1280x720', label: '1280x720' },
						{ id: '1920x1080', label: '1920x1080' },
						{ id: '3840x2160', label: '3840x2160' },
					],
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Rate (no screen)',
					id: 'rate',
					default: 'auto',
					choices: [
						{ id: 'keep', label: 'Keep' },
						{ id: 'auto', label: "Auto (the show's, or 60)" },
						{ id: '23.976', label: '23.98' },
						{ id: '24', label: '24' },
						{ id: '25', label: '25' },
						{ id: '29.97', label: '29.97' },
						{ id: '30', label: '30' },
						{ id: '50', label: '50' },
						{ id: '59.94', label: '59.94' },
						{ id: '60', label: '60' },
					],
				},
				{ type: 'number', label: 'Display (on a screen)', id: 'display', default: 1, min: 1, max: 16, asInteger: true },
			],
			callback: async ({ options }) => {
				const output = Math.max(1, Math.round(Number(options.output) || 1))
				send(`OUTPUT SELECT ${output}`)
				if (String(options.mode ?? 'none') === 'screen') {
					send(`DISPLAY ${Math.max(1, Math.round(Number(options.display) || 1))}`)
					return
				}
				const parts = ['DISPLAY NONE']
				const size = String(options.size ?? 'keep')
				const rate = String(options.rate ?? 'keep')
				if (size !== 'keep') parts.push(size)
				if (rate !== 'keep') parts.push(rate)
				send(parts.join(' '))
			},
		},
		output_monitor: {
			name: 'Desk monitor: which output it shows',
			description: "0 gives the monitor back to the playlist's own output.",
			options: [
				{
					type: 'number',
					label: "Output (0 = the playlist's)",
					id: 'output',
					default: 0,
					min: 0,
					max: 16,
					asInteger: true,
				},
			],
			callback: async ({ options }) => {
				const n = Math.max(0, Math.round(Number(options.output) || 0))
				send(n === 0 ? 'OUTPUT MONITOR PLAYLIST' : `OUTPUT MONITOR ${n}`)
			},
		},
		group_make: {
			name: 'Group cues: make a group of the selected cues',
			options: [],
			callback: async () => send('CUEGROUP MAKE'),
		},
		group_ungroup: {
			name: 'Group cues: ungroup',
			options: [],
			callback: async () => send('CUEGROUP UNGROUP'),
		},
		group_mode: {
			name: 'Group cues: how the group plays',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Plays',
					id: 'mode',
					default: 'sequence',
					choices: ['sequence', 'layers', 'mosaic', 'timeline', 'multiout'].map((id) => ({
						id,
						label: id.toUpperCase(),
					})),
				},
			],
			callback: async ({ options }) => send(`CUEGROUP MODE ${choice(options.mode, 'sequence')}`),
		},
		spoken: {
			name: 'Spoken countdown: on or off',
			options: [onOffOption()],
			callback: async ({ options }) => send(`SPOKEN ${choice(options.state, 'on')}`),
		},
		crew: {
			name: 'Crew pages: on or off',
			options: [onOffOption()],
			callback: async ({ options }) => send(`CREW ${choice(options.state, 'on')}`),
		},
		info: {
			name: 'INFO panel: open, close or toggle',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'INFO',
					id: 'state',
					default: 'toggle',
					choices: ['open', 'close', 'toggle'].map((id) => ({ id, label: id[0].toUpperCase() + id.slice(1) })),
				},
			],
			callback: async ({ options }) => send(`INFO ${choice(options.state, 'toggle')}`),
		},
		avsync_card: {
			name: 'A/V Sync: add the test card',
			description: 'Adds an A/V Sync cue: one white frame a second with a 1 kHz burst, then an L and an R ident tone.',
			options: [],
			callback: async () => send('PATTERN ADD av-sync'),
		},
		avsync_screen: {
			name: 'A/V Sync: show or hide the analyser',
			description:
				"The A/V SYNC screen on the desk's monitor: how far the focused playlist's sound is from its picture.",
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Analyser',
					id: 'state',
					default: 'show',
					choices: [
						{ id: 'show', label: 'Show' },
						{ id: 'hide', label: 'Hide' },
					],
				},
			],
			callback: async ({ options }) => {
				if (choice(options.state, 'show') === 'HIDE') {
					send('SCOPES BIG off')
					send('SCOPES PROGRAM')
				} else {
					send('SCOPES SCOPES')
					send('SCOPES BIG avsync')
				}
			},
		},
		avsync_measure: {
			name: 'A/V Sync: measure again, or measure with the screen shut',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Do',
					id: 'mode',
					default: 'reset',
					choices: [
						{ id: 'reset', label: 'Measure again' },
						{ id: 'on', label: 'Keep measuring with the screen shut' },
						{ id: 'off', label: 'Stop measuring' },
					],
				},
			],
			callback: async ({ options }) => send(`SCOPES AVSYNC ${choice(options.mode, 'reset')}`),
		},
		output_flip: {
			name: 'Output mirror',
			description: 'Mirrors the focused output (rear projection, a mirror in the path).',
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Mirror',
					id: 'flip',
					default: 'next',
					choices: [
						{ id: 'off', label: 'Off' },
						{ id: 'h', label: 'Horizontal' },
						{ id: 'v', label: 'Vertical' },
						{ id: 'both', label: 'Both' },
						{ id: 'next', label: 'Next' },
					],
				},
			],
			callback: ({ options }) => send(`VIDEO OUTPUT FLIP ${options.flip ?? 'next'}`),
		},
		layout: {
			name: 'Desk layout',
			description: 'Switches the desk to a saved layout by name; SHOW or EDIT is Operator mode.',
			options: [{ type: 'textinput', label: 'Layout', id: 'name', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const name = String(options.name ?? '').trim()
				if (name.length > 0) send(`LAYOUT ${name}`)
			},
		},
		playlist_name: {
			name: 'Rename the focused playlist',
			description: 'Blank gives the default name back.',
			options: [{ type: 'textinput', label: 'Name', id: 'name', default: '', useVariables: true }],
			callback: async ({ options }) => send(`NAME ${String(options.name ?? '').trim()}`.trim()),
		},

		custom: {
			name: 'Custom command',
			description: 'Any Deckboy remote command, sent verbatim. See MANUAL.md section 22 for the full vocabulary.',
			options: [{ type: 'textinput', label: 'Command', id: 'command', default: '', useVariables: true }],
			callback: async ({ options }) => {
				const command = String(options.command ?? '')
				if (command.trim().length > 0) send(command.trim())
			},
		},
	}
}
