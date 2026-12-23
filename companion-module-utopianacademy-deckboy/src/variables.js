/*
 * Variables — Deckboy's STATUS reply reshaped into $(deckboy:...) tokens for
 * button text, so a Stream Deck key can read out the live cue name and count
 * itself down without any button-level scripting.
 *
 * Deck and output variables are declared for a fixed span rather than for
 * exactly the decks that exist right now: Companion resolves variable names at
 * button-edit time, and definitions that appear and vanish as a show is loaded
 * would leave buttons referencing tokens Companion says are unknown.
 */

import { remainingSeconds, secondsToClock } from './protocol.js'

// SIXTEEN, because Deckboy has sixteen: kMaxDecks and kMaxOutputs are both 16
// in native/core/constants.hpp. These were four while the deck and output
// OPTIONS offered 1-16, so a button could address playlist 7 -- a real one --
// and every variable about it was empty.
//
// Exported so actions.js and feedbacks.js build their option ranges from the
// same number. Three files each carrying their own copy is how they came
// apart.
export const MAX_DECKS = 16
export const MAX_OUTPUTS = 16

export function buildVariableDefinitions() {
	const definitions = [
		{ variableId: 'connected', name: 'Connected to Deckboy (yes/no)' },
		{ variableId: 'version', name: 'Deckboy version' },
		{ variableId: 'focused_deck', name: 'Focused deck number' },
		{ variableId: 'deck_count', name: 'Deck count' },
		{ variableId: 'output_count', name: 'Output count' },
		{ variableId: 'master_volume', name: 'Master volume (%)' },
		{ variableId: 'master_dimmer', name: 'Master dimmer (%)' },
		{ variableId: 'blackout', name: 'Blackout (on/off)' },
		{ variableId: 'panic_profile', name: 'Panic profile' },
		{ variableId: 'find_token', name: 'Find: search token' },
		{ variableId: 'find_matches', name: 'Find: match count' },
		{ variableId: 'vj', name: 'VJ mode (on/off)' },
		{ variableId: 'vj_mix', name: 'VJ crossfader (%, 0 is deck A)' },
		{ variableId: 'vj_sound', name: 'VJ crossfader: sound (off, smooth, cut)' },
		{ variableId: 'vj_bpm', name: 'VJ tempo (BPM)' },
		{ variableId: 'tracker', name: 'Music tracker (stopped, song, pattern)' },
	]

	for (let d = 1; d <= MAX_DECKS; d++) {
		definitions.push(
			{ variableId: `deck${d}_name`, name: `Deck ${d}: name` },
			{ variableId: `deck${d}_status`, name: `Deck ${d}: transport status` },
			{ variableId: `deck${d}_cue`, name: `Deck ${d}: live cue name` },
			{ variableId: `deck${d}_cue_id`, name: `Deck ${d}: live cue id` },
			{ variableId: `deck${d}_selected`, name: `Deck ${d}: selected cue number` },
			{ variableId: `deck${d}_active`, name: `Deck ${d}: live cue number` },
			{ variableId: `deck${d}_position`, name: `Deck ${d}: position` },
			{ variableId: `deck${d}_duration`, name: `Deck ${d}: duration` },
			{ variableId: `deck${d}_remaining`, name: `Deck ${d}: time remaining` },
			{ variableId: `deck${d}_remaining_seconds`, name: `Deck ${d}: time remaining (seconds)` },
			{ variableId: `deck${d}_volume`, name: `Deck ${d}: fader (%)` },
			{ variableId: `deck${d}_raster`, name: `Deck ${d}: raster` },
			{ variableId: `deck${d}_audio_device`, name: `Deck ${d}: audio device` },
			{ variableId: `deck${d}_timecode`, name: `Deck ${d}: timecode` },
			{ variableId: `deck${d}_eq_low`, name: `Deck ${d}: bass (dB, or kill)` },
			{ variableId: `deck${d}_eq_mid`, name: `Deck ${d}: mid (dB, or kill)` },
			{ variableId: `deck${d}_eq_high`, name: `Deck ${d}: treble (dB, or kill)` },
			{ variableId: `deck${d}_bpm`, name: `Deck ${d}: the track's tempo (BPM)` },
			{ variableId: `deck${d}_turntable`, name: `Deck ${d}: turntable (off, on, held)` },
			{ variableId: `deck${d}_room`, name: `Deck ${d}: place in the room (x,y or off)` },
		)
	}

	for (let o = 1; o <= MAX_OUTPUTS; o++) {
		definitions.push(
			{ variableId: `output${o}_name`, name: `Output ${o}: name` },
			{ variableId: `output${o}_enabled`, name: `Output ${o}: enabled (on/off)` },
			{ variableId: `output${o}_health`, name: `Output ${o}: health` },
			{ variableId: `output${o}_type`, name: `Output ${o}: type` },
			{ variableId: `output${o}_display`, name: `Output ${o}: display number` },
			{ variableId: `output${o}_fps`, name: `Output ${o}: output fps` },
		)
	}

	// base 2.x takes the definitions as an OBJECT keyed by variable id rather
	// than an array of {variableId, name}. They are still built as a list
	// because the deck and output blocks are generated in loops; the keying
	// happens once, on the way out.
	return Object.fromEntries(definitions.map(({ variableId, name }) => [variableId, { name }]))
}

// 128.00 reads 128 on a key, and 127.95 stays as it is.
function shortNumber(text) {
	const n = Number(text)
	return text === undefined || text === '' || !Number.isFinite(n) ? '' : String(n)
}
function percent(text) {
	const n = Number(text)
	return text === undefined || text === '' || !Number.isFinite(n) ? '' : String(Math.round(n * 100))
}

/** Map the parsed status into the flat variable object Companion wants. */
export function buildVariableValues(state) {
	const g = state.global ?? {}
	const values = {
		connected: state.connected ? 'yes' : 'no',
		version: g.version ?? '',
		focused_deck: g.focus ?? '',
		deck_count: g.decks ?? '',
		output_count: g.outputs ?? '',
		master_volume: g.master_vol ?? '',
		master_dimmer: g.master_dimmer ?? '',
		blackout: g.blackout ?? '',
		panic_profile: g.panic_profile ?? '',
		find_token: g.find ?? '',
		find_matches: g.find_matches ?? '',
		vj: g.vj ?? '',
		vj_mix: percent(g.vj_mix),
		vj_sound: g.vj_sound ?? '',
		vj_bpm: shortNumber(g.vj_bpm),
		tracker: g.music ?? '',
	}

	for (let d = 1; d <= MAX_DECKS; d++) {
		const f = state.decks.get(d) ?? {}
		const remaining = remainingSeconds(f)
		values[`deck${d}_name`] = f.name ?? ''
		values[`deck${d}_status`] = f.status ?? ''
		values[`deck${d}_cue`] = f.cue ?? ''
		values[`deck${d}_cue_id`] = f.cue_id ?? ''
		values[`deck${d}_selected`] = f.selected ?? ''
		values[`deck${d}_active`] = f.active ?? ''
		values[`deck${d}_position`] = f.pos ?? ''
		values[`deck${d}_duration`] = f.dur ?? ''
		values[`deck${d}_remaining`] = secondsToClock(remaining)
		values[`deck${d}_remaining_seconds`] = remaining === null ? '' : Math.round(remaining)
		values[`deck${d}_volume`] = f.vol ?? ''
		values[`deck${d}_raster`] = f.raster ?? ''
		values[`deck${d}_audio_device`] = f.audio ?? ''
		values[`deck${d}_timecode`] = f.tc ?? ''
		values[`deck${d}_eq_low`] = f.eq_low ?? ''
		values[`deck${d}_eq_mid`] = f.eq_mid ?? ''
		values[`deck${d}_eq_high`] = f.eq_high ?? ''
		values[`deck${d}_bpm`] = shortNumber(f.cue_bpm)
		values[`deck${d}_turntable`] = f.turntable ?? ''
		values[`deck${d}_room`] = f.room ?? ''
	}

	for (let o = 1; o <= MAX_OUTPUTS; o++) {
		const f = state.outputs.get(o) ?? {}
		values[`output${o}_name`] = f.name ?? ''
		values[`output${o}_enabled`] = f.enabled ?? ''
		values[`output${o}_health`] = f.health ?? ''
		values[`output${o}_type`] = f.type ?? ''
		values[`output${o}_display`] = f.display ?? ''
		values[`output${o}_fps`] = f.output_fps ?? ''
	}

	return values
}
