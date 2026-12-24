/*
 * Presets — drag-and-drop buttons that already carry their feedback wiring.
 * The point is that a new user gets a working, self-colouring transport page
 * without having to know which feedback goes with which action.
 *
 * base 2.x split presets in two. A preset no longer carries a `category`
 * string; the grouping is a SEPARATE structure passed alongside the
 * definitions, and the preset type is 'simple' rather than 'button'. The
 * sections below are the old categories, in the order an operator meets them.
 */

import { combineRgb } from '@companion-module/base'

const WHITE = combineRgb(255, 255, 255)
const BLACK = combineRgb(0, 0, 0)
const DARK = combineRgb(20, 20, 20)
const RED = combineRgb(200, 0, 0)
const GREEN = combineRgb(0, 160, 60)
const AMBER = combineRgb(210, 130, 0)

// Both exports are thin wrappers over this: the presets and the sections are
// built together from one pass, so neither can go stale against the other, and
// nothing is kept in module state between calls.
function buildAll() {
	const presets = {}
	const sections = new Map()

	// `category` is still an argument: it is what buildPresetSections() groups
	// on, so the two cannot drift apart the way a separate hand-written list
	// would. It is recorded here and stripped from the definition itself.
	const button = (id, category, name, text, actionId, options = {}, feedbacks = [], size = '18') => {
		sections.set(category, [...(sections.get(category) ?? []), id])
		presets[id] = {
			type: 'simple',
			name,
			style: { text, size, color: WHITE, bgcolor: DARK },
			steps: [{ down: [{ actionId, options }], up: [] }],
			feedbacks,
		}
	}

	// ── Transport ──
	button('take', 'Transport', 'Take', 'TAKE', 'take', { deck: 0 }, [
		{ feedbackId: 'deck_has_live_cue', options: { deck: 0 }, style: { bgcolor: RED, color: WHITE } },
	])
	button('go', 'Transport', 'GO', 'GO', 'go', { deck: 0 }, [
		{ feedbackId: 'deck_status', options: { deck: 0, status: 'Playing' }, style: { bgcolor: GREEN, color: WHITE } },
	])
	button('pause', 'Transport', 'Pause', 'PAUSE', 'pause', { deck: 0 }, [
		{ feedbackId: 'deck_status', options: { deck: 0, status: 'Paused' }, style: { bgcolor: AMBER, color: BLACK } },
	])
	button('stop', 'Transport', 'Stop', 'STOP', 'stop', { deck: 0 })
	button('rerack', 'Transport', 'Rerack', 'RERACK', 'rerack', { deck: 0 })
	button('skip_next', 'Transport', 'Skip forward', 'SKIP\\n>|', 'skip_next', { deck: 0 })
	button('skip_prev', 'Transport', 'Skip back', 'SKIP\\n|<', 'skip_prev', { deck: 0 })
	button('select_next', 'Transport', 'Select next', 'SEL\\n▼', 'select_next', { deck: 0 })
	button('select_prev', 'Transport', 'Select previous', 'SEL\\n▲', 'select_prev', { deck: 0 })

	// ── Status readouts ──
	sections.set('Status', [...(sections.get('Status') ?? []), 'now_playing'])
	presets['now_playing'] = {
		type: 'simple',
		name: 'Now playing (cue name + remaining)',
		style: {
			text: '$(deckboy:deck1_cue)\\n$(deckboy:deck1_remaining)',
			size: '14',
			color: WHITE,
			bgcolor: DARK,
		},
		steps: [{ down: [], up: [] }],
		feedbacks: [
			{ feedbackId: 'deck_status', options: { deck: 1, status: 'Playing' }, style: { bgcolor: GREEN, color: WHITE } },
			{
				feedbackId: 'deck_remaining_below',
				options: { deck: 1, seconds: 20 },
				style: { bgcolor: AMBER, color: BLACK },
			},
		],
	}
	sections.set('Status', [...(sections.get('Status') ?? []), 'connection'])
	presets['connection'] = {
		type: 'simple',
		name: 'Connection watchdog',
		style: { text: 'DECKBOY\\n$(deckboy:connected)', size: '14', color: WHITE, bgcolor: DARK },
		steps: [{ down: [], up: [] }],
		feedbacks: [{ feedbackId: 'connection_lost', options: {}, style: { bgcolor: RED, color: WHITE } }],
	}

	// ── Multiview and Motion ──
	button('multiview_toggle', 'Multiview', 'Multiview on/off', 'MULTI\\nVIEW', 'multiview', { state: 'toggle' })
	button('multiview_grid', 'Multiview', 'Multiview: even grid', 'GRID', 'multiview_layout', { layout: 'grid' })
	button('multiview_big', 'Multiview', 'Multiview: one big', 'ONE\\nBIG', 'multiview_layout', { layout: 'big' })
	button('multiview_twotop', 'Multiview', 'Multiview: two big on top', 'TWO\\nTOP', 'multiview_layout', {
		layout: 'twotop',
	})
	button('motion_on', 'Motion', 'Motion on', 'MOTION\\nON', 'motion', { state: 'on' })
	button('motion_off', 'Motion', 'Motion off', 'MOTION\\nOFF', 'motion', { state: 'off' })

	// ── Output ──
	button('output_toggle', 'Output', 'Output on/off', 'OUT\\nON/OFF', 'output_enable', { state: 'toggle' }, [
		{ feedbackId: 'output_enabled', options: { output: 1 }, style: { bgcolor: GREEN, color: WHITE } },
		{ feedbackId: 'output_health', options: { output: 1, health: 'error' }, style: { bgcolor: RED, color: WHITE } },
	])
	button('fullscreen', 'Output', 'Toggle fullscreen', 'FULL\\nSCREEN', 'output_fullscreen', {})
	button('clear', 'Output', 'Clear to black', 'CLEAR', 'clear', {})
	button('blackout', 'Output', 'Blackout', 'BLACK\\nOUT', 'blackout', { state: 'toggle' }, [
		{ feedbackId: 'blackout_active', options: {}, style: { bgcolor: RED, color: WHITE } },
	])
	sections.set('Output', [...(sections.get('Output') ?? []), 'panic'])
	presets['panic'] = {
		type: 'simple',
		name: 'PANIC',
		style: { text: 'PANIC', size: '18', color: WHITE, bgcolor: RED },
		steps: [{ down: [{ actionId: 'panic', options: {} }], up: [] }],
		feedbacks: [],
	}

	// ── Cue tally: one preset the operator duplicates per cue ──
	sections.set('Cues', [...(sections.get('Cues') ?? []), 'cue_tally'])
	presets['cue_tally'] = {
		type: 'simple',
		name: 'Cue button with tally (edit the cue number)',
		style: { text: 'CUE 1', size: '18', color: WHITE, bgcolor: DARK },
		steps: [{ down: [{ actionId: 'take_cue', options: { deck: 0, cue: '1' } }], up: [] }],
		feedbacks: [
			{ feedbackId: 'cue_is_selected', options: { deck: 0, cue: '1' }, style: { bgcolor: GREEN, color: WHITE } },
			{ feedbackId: 'cue_is_live', options: { deck: 0, cue: '1' }, style: { bgcolor: RED, color: WHITE } },
		],
	}

	// ── DJ decks and turntables (the Deckboy version after 0.99.437) ──
	for (const [deck, side] of [
		[1, 'A'],
		[2, 'B'],
	]) {
		for (const [band, word] of [
			['low', 'BASS'],
			['mid', 'MID'],
			['high', 'TREBLE'],
		]) {
			button(
				`dj_kill_${band}_${deck}`,
				'DJ',
				`Deck ${deck}: ${word.toLowerCase()} kill`,
				`${side} ${word}\\nKILL`,
				'deck_eq',
				{ deck, band, what: 'toggle', db: 0 },
				[{ feedbackId: 'deck_eq_killed', options: { deck, band }, style: { bgcolor: RED, color: WHITE } }],
				'14',
			)
		}
		button(
			`dj_sync_${deck}`,
			'DJ',
			`Deck ${deck}: sync to the VJ tempo`,
			`${side} SYNC\\n$(deckboy:deck${deck}_bpm)`,
			'tempo',
			{ deck, what: 'sync', bpm: 120 },
			[],
			'14',
		)
		// One key that is a hand: down holds the record, up lets it go.
		sections.set('DJ', [...(sections.get('DJ') ?? []), `dj_hold_${deck}`])
		presets[`dj_hold_${deck}`] = {
			type: 'simple',
			name: `Deck ${deck}: hold the record while pressed`,
			style: { text: `${side} HOLD\\nRECORD`, size: '14', color: WHITE, bgcolor: DARK },
			steps: [
				{
					down: [{ actionId: 'turntable', options: { deck, what: 'hold' } }],
					up: [{ actionId: 'turntable', options: { deck, what: 'release' } }],
				},
			],
			feedbacks: [
				{ feedbackId: 'turntable_is', options: { deck, state: 'held' }, style: { bgcolor: AMBER, color: BLACK } },
			],
		}
	}
	button('dj_tap', 'DJ', 'Tap the VJ tempo', 'TAP\\n$(deckboy:vj_bpm)', 'vj_tap', {}, [], '14')
	button('dj_mode', 'DJ', 'VJ mode on/off', 'VJ', 'vj_mode', { state: 'toggle' }, [
		{ feedbackId: 'vj_mode_on', options: {}, style: { bgcolor: GREEN, color: WHITE } },
	])

	// ── A sound in the room: nine places for deck 1, a two second glide ──
	for (const [id, words, x, y] of [
		['front_left', 'FRONT\\nLEFT', -80, 80],
		['front', 'FRONT', 0, 100],
		['front_right', 'FRONT\\nRIGHT', 80, 80],
		['left', 'LEFT', -100, 0],
		['middle', 'MIDDLE', 0, 0],
		['right', 'RIGHT', 100, 0],
		['back_left', 'BACK\\nLEFT', -80, -80],
		['back', 'BACK', 0, -100],
		['back_right', 'BACK\\nRIGHT', 80, -80],
	]) {
		const name = words.replace('\\n', ' ').toLowerCase()
		button(`room_${id}`, 'Room', `Deck 1's sound glides to the ${name}`, words, 'room_place', { deck: 1, x, y, seconds: 2 }, [], '14')
	}
	button('room_off', 'Room', "Deck 1's sound to its own outputs", 'ROOM\\nOFF', 'room_state', { deck: 1, what: 'off' }, [], '14')

	// ── The media encoder ──
	button('encode_selected', 'Encoder', 'Convert the selected cues', 'CON\\nVERT', 'encode_convert', { which: 'selected' }, [], '14')
	button('encode_all', 'Encoder', 'Convert every clip that needs it', 'CONVERT\\nALL', 'encode_convert', { which: 'all' }, [], '14')
	button('encode_pause', 'Encoder', 'Pause the queue, or go on', 'QUEUE\\nPAUSE', 'encode_queue', { what: 'pause' }, [], '14')
	button('encode_back', 'Encoder', 'The selected cues play their original files', 'USE\\nORIGINAL', 'encode_back', {}, [], '14')

	// ── The music tracker ──
	const TRACKER = 'Music tracker'
	button('tracker_play', TRACKER, 'Play the song', 'SONG\\nPLAY', 'tracker_song', { what: 'play' }, [
		{ feedbackId: 'tracker_playing', options: { what: 'song' }, style: { bgcolor: GREEN, color: WHITE } },
	])
	button('tracker_pattern', TRACKER, 'Loop the pattern', 'LOOP\\nPATT', 'tracker_song', { what: 'pattern' }, [
		{ feedbackId: 'tracker_playing', options: { what: 'pattern' }, style: { bgcolor: GREEN, color: WHITE } },
	])
	button('tracker_stop', TRACKER, 'Stop the music', 'SONG\\nSTOP', 'tracker_song', { what: 'stop' })
	button('tracker_mute', TRACKER, 'Mute a channel (edit the number)', 'MUTE 1', 'tracker_channel', {
		channel: 1,
		what: 'toggle',
	})
	button('tracker_solo', TRACKER, 'Solo a channel (edit the number)', 'SOLO 1', 'tracker_channel', {
		channel: 1,
		what: 'solo',
	})

	// ── Sutekh Time Tunneller and Swirl (Deckboy 0.99.436): act on the selected cue ──
	const SOURCES = 'Sutekh and Swirl'
	button('sutekh_add', SOURCES, 'Add a Sutekh Time Tunneller cue', 'SUTEKH\\n+ CUE', 'sutekh_add', {}, [], '14')
	button(
		'sutekh_travel_on',
		SOURCES,
		'Sutekh: travel through the machines',
		'SUTEKH\\nTRAVEL',
		'sutekh_set',
		{ control: 'travel', value: '60' },
		[],
		'14',
	)
	button(
		'sutekh_travel_off',
		SOURCES,
		'Sutekh: stay at this machine',
		'SUTEKH\\nSTAY',
		'sutekh_set',
		{ control: 'travel', value: '0' },
		[],
		'14',
	)
	button(
		'sutekh_first',
		SOURCES,
		'Sutekh: go to 1962 (ANIMAC)',
		'SUTEKH\\n1962',
		'sutekh_machine',
		{ which: 'machine', machine: '1' },
		[],
		'14',
	)
	button(
		'sutekh_last',
		SOURCES,
		'Sutekh: go to 2026 (Videomancer)',
		'SUTEKH\\n2026',
		'sutekh_machine',
		{ which: 'machine', machine: '29' },
		[],
		'14',
	)
	button('swirl_swirl', SOURCES, 'Swirl: mode Swirl', 'SWIRL', 'swirl_mode', { mode: '0' }, [], '14')
	button('swirl_strata', SOURCES, 'Swirl: mode Strata', 'SWIRL\\nSTRATA', 'swirl_mode', { mode: '1' }, [], '14')
	button('swirl_folded', SOURCES, 'Swirl: mode Paint', 'SWIRL\\nPAINT', 'swirl_mode', { mode: '2' }, [], '14')
	button('swirl_echo', SOURCES, 'Swirl: mode Echo', 'SWIRL\\nECHO', 'swirl_mode', { mode: '3' }, [], '14')

	const structure = [...sections.entries()].map(([name, presetIds]) => ({
		id: name.toLowerCase(),
		name,
		definitions: presetIds,
	}))
	return { presets, structure }
}

export function buildPresets() {
	return buildAll().presets
}

/**
 * The section structure base 2.x wants as setPresetDefinitions' first argument.
 * Derived from the same `category` labels the presets declare, so a preset can
 * never end up defined but unreachable in the UI.
 */
export function buildPresetSections() {
	return buildAll().structure
}
