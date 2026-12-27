/*
 * Feedbacks — the half of a control surface that Generic TCP/UDP could never
 * do. Buttons colour themselves from Deckboy's polled STATUS, so the Stream
 * Deck shows deck state, output health and live-cue tally at a glance instead
 * of being a write-only remote.
 */

import { MAX_DECKS, MAX_OUTPUTS } from './variables.js'
import { combineRgb } from '@companion-module/base'
import { isOn, remainingSeconds } from './protocol.js'

const RED = combineRgb(200, 0, 0)
const GREEN = combineRgb(0, 160, 60)
const AMBER = combineRgb(210, 130, 0)
const WHITE = combineRgb(255, 255, 255)
const BLACK = combineRgb(0, 0, 0)

export function buildFeedbacks(self) {
	// Deck 0 means "whichever deck has focus", matching the actions.
	const deckOption = {
		type: 'number',
		label: 'Deck (0 = focused deck)',
		id: 'deck',
		default: 0,
		min: 0,
		max: MAX_DECKS,
		asInteger: true,
	}
	const deckFields = (options) => {
		const requested = Number(options?.deck ?? 0)
		const index = requested > 0 ? requested : Number(self.state.global?.focus ?? 1)
		return self.state.decks.get(index)
	}

	return {
		deck_status: {
			type: 'boolean',
			name: 'Deck transport state',
			description: 'Colour a button while a deck is playing, paused or stopped.',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'State',
					id: 'status',
					default: 'Playing',
					choices: [
						{ id: 'Playing', label: 'Playing' },
						{ id: 'Paused', label: 'Paused' },
						{ id: 'Stopped', label: 'Stopped' },
					],
				},
			],
			callback: ({ options }) => deckFields(options)?.status === options.status,
		},

		deck_has_live_cue: {
			type: 'boolean',
			name: 'Deck has a cue live',
			defaultStyle: { bgcolor: RED, color: WHITE },
			options: [deckOption],
			callback: ({ options }) => {
				const active = deckFields(options)?.active
				return active !== undefined && active !== '' && active !== '0'
			},
		},

		cue_is_live: {
			type: 'boolean',
			name: 'Specific cue is live (tally)',
			description: 'Turns a cue button red while that exact cue is the one on air.',
			defaultStyle: { bgcolor: RED, color: WHITE },
			options: [deckOption, { type: 'textinput', label: 'Cue number', id: 'cue', default: '1', useVariables: true }],
			// base 2.x hands the callback option values that already have their
			// variables and expressions resolved; parseVariablesInString is gone.
			// A blank Cue number matches nothing: with no cue live the deck's side is
			// blank too, and the tally used to light exactly when nothing was on air.
			callback: ({ options }) => {
				const cue = String(options.cue ?? '').trim()
				return cue !== '' && String(deckFields(options)?.active ?? '') === cue
			},
		},

		cue_is_selected: {
			type: 'boolean',
			name: 'Specific cue is selected (preview)',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
			options: [deckOption, { type: 'textinput', label: 'Cue number', id: 'cue', default: '1', useVariables: true }],
			callback: ({ options }) => {
				const cue = String(options.cue ?? '').trim()
				return cue !== '' && String(deckFields(options)?.selected ?? '') === cue
			},
		},

		deck_remaining_below: {
			type: 'boolean',
			name: 'Deck time remaining below threshold',
			description: 'The "wrap it up" warning — colour a button when a cue is nearly out.',
			defaultStyle: { bgcolor: AMBER, color: BLACK },
			options: [deckOption, { type: 'number', label: 'Seconds', id: 'seconds', default: 20, min: 1, max: 3600 }],
			callback: ({ options }) => {
				const fields = deckFields(options)
				if (fields?.status !== 'Playing') return false
				const remaining = remainingSeconds(fields)
				return remaining !== null && remaining <= Number(options.seconds)
			},
		},

		output_enabled: {
			type: 'boolean',
			name: 'Output armed',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
			options: [
				{
					type: 'number',
					label: 'Output (1-based)',
					id: 'output',
					default: 1,
					min: 1,
					max: MAX_OUTPUTS,
					asInteger: true,
				},
			],
			callback: ({ options }) => isOn(self.state.outputs.get(Number(options.output))?.enabled),
		},

		output_health: {
			type: 'boolean',
			name: 'Output health',
			description: 'Catch an output that has dropped out of fullscreen or lost its display.',
			defaultStyle: { bgcolor: RED, color: WHITE },
			options: [
				{
					type: 'number',
					label: 'Output (1-based)',
					id: 'output',
					default: 1,
					min: 1,
					max: MAX_OUTPUTS,
					asInteger: true,
				},
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'Health',
					id: 'health',
					default: 'error',
					choices: [
						{ id: 'live', label: 'Live' },
						{ id: 'armed', label: 'Armed' },
						{ id: 'recovering', label: 'Recovering' },
						{ id: 'error', label: 'Error' },
						{ id: 'off', label: 'Off' },
					],
				},
			],
			callback: ({ options }) =>
				String(self.state.outputs.get(Number(options.output))?.health ?? '').toLowerCase() === options.health,
		},

		blackout_active: {
			type: 'boolean',
			name: 'Blackout active',
			defaultStyle: { bgcolor: RED, color: WHITE },
			options: [],
			callback: () => isOn(self.state.global?.blackout),
		},

		vj_mode_on: {
			type: 'boolean',
			name: 'VJ mode is on',
			description: 'Needs the Deckboy version after 0.99.437.',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
			options: [],
			callback: () => isOn(self.state.global?.vj),
		},

		vj_sound_is: {
			type: 'boolean',
			name: 'VJ crossfader’s sound is',
			description: 'Needs the Deckboy version after 0.99.437.',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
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
			callback: ({ options }) => self.state.global?.vj_sound === options.curve,
		},

		deck_eq_killed: {
			type: 'boolean',
			name: 'DJ: an EQ band is killed',
			description: 'Needs the Deckboy version after 0.99.437.',
			defaultStyle: { bgcolor: RED, color: WHITE },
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
			],
			callback: ({ options }) => deckFields(options)?.[`eq_${options.band}`] === 'kill',
		},

		turntable_is: {
			type: 'boolean',
			name: 'Turntable state',
			description: 'Needs the Deckboy version after 0.99.437.',
			defaultStyle: { bgcolor: AMBER, color: BLACK },
			options: [
				deckOption,
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'It is',
					id: 'state',
					default: 'held',
					choices: [
						{ id: 'held', label: 'Held' },
						{ id: 'on', label: 'A turntable, held or not' },
						{ id: 'needle', label: 'Set to follow a control record' },
					],
				},
			],
			callback: ({ options }) => {
				const fields = deckFields(options)
				if (options.state === 'needle') return isOn(fields?.needle)
				const now = fields?.turntable
				return options.state === 'held' ? now === 'held' : now === 'held' || now === 'on'
			},
		},

		tracker_playing: {
			type: 'boolean',
			name: 'Music tracker is playing',
			description: 'Needs the Deckboy version after 0.99.437.',
			defaultStyle: { bgcolor: GREEN, color: WHITE },
			options: [
				{
					type: 'dropdown',
					disableAutoExpression: true,
					label: 'What',
					id: 'what',
					default: 'any',
					choices: [
						{ id: 'any', label: 'The song or a pattern' },
						{ id: 'song', label: 'The song' },
						{ id: 'pattern', label: 'A pattern' },
					],
				},
			],
			callback: ({ options }) => {
				const now = self.state.global?.music
				return options.what === 'any' ? now === 'song' || now === 'pattern' : now === options.what
			},
		},

		connection_lost: {
			type: 'boolean',
			name: 'Deckboy unreachable',
			description: 'So the surface shows the desk is deaf rather than silently doing nothing.',
			defaultStyle: { bgcolor: RED, color: WHITE },
			options: [],
			callback: () => !self.state.connected,
		},
	}
}
