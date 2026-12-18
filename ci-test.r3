Rebol [
	Title:   "Rebol/Bzip2 extension CI test"
	Needs:   3.22.5
	Purpose: {
		Exercises the extension's whole command surface - the one-shot
		commands, the `bzip2` method of the native COMPRESS/DECOMPRESS, the
		streaming API, and the ways the commands can refuse a call.

		Usage:
			r3 ci-test.r3            ;; full run
			r3 ci-test.r3 --quick    ;; skips the recycle loop

		Exits with 1 if any assertion failed, so it can gate CI.
	}
]

print ["Running test on Rebol build:" mold to-block system/build]
system/options/quiet: false
system/options/log/rebol: 4

;; Modules location: REBOL_MODULES_DIR (the build output), when set, else the
;; current directory on CI, else Rebol's default.
case [
	modules-dir: get-env 'REBOL_MODULES_DIR [
		system/options/modules: dirize to-rebol-file modules-dir
	]
	any ["true" = get-env "CI"  "true" = get-env "GITHUB_ACTIONS"][
		system/options/modules: what-dir
	]
]

bzip2: import bzip2

print as-yellow "Content of the module..."
? bzip2

;;=============================================================================
;; Minimal self-contained harness
;;=============================================================================

test-count: 0
fail-count: 0
skip-count: 0
failed: copy []

group: func ["Starts a named group of tests" name [string!]][
	print ajoin [lf as-yellow "== " as-yellow name]
]

;; NOTE: plain `func` with explicit locals - `function` would collect the
;; counter set-words as locals and the totals would never move.
;;
;; A test block must EVALUATE to true; anything else counts as a failure and
;; is printed as the detail, so a check can hand back a string saying what
;; went wrong. Never use `return` inside one - it would return from
;; `--test--` itself and the result would never be counted.
--test--: func [
	"Passes when the code block evaluates to true"
	name [string!]
	code [block!]
	/local result
][
	test-count: test-count + 1
	result: try code
	case [
		error? :result [
			fail-count: fail-count + 1
			append failed name
			print [as-red "[FAIL]" name]
			print [as-red "      " mold/flat :result]
		]
		:result = true [
			print [as-green "[ ok ]" name]
		]
		true [
			fail-count: fail-count + 1
			append failed name
			print [as-red "[FAIL]" name "=>" mold/flat/part :result 60]
		]
	]
	:result
]

--skip--: func ["Counts a test which cannot run here" name [string!]][
	skip-count: skip-count + 1
	print [as-purple "[skip]" name]
]

--rejects--: func [
	"Checks that the code is refused with an error"
	label [string!]
	code  [block!]
][
	--test-- ajoin [label " is refused"] compose/only [error? try (code)]
]

summary: does [
	print ajoin [lf as-yellow "-----------------------------------------------------------------------------"]
	print [
		"tests:" test-count
		as-green ajoin ["passed: " test-count - fail-count - skip-count]
		either fail-count > 0 [as-red ajoin ["failed: " fail-count]][ajoin ["failed: " fail-count]]
		as-purple ajoin ["skipped: " skip-count]
	]
	if fail-count > 0 [
		print as-red ajoin ["^/Failed tests:^/  " mold/flat failed]
	]
	print ""
	quit/return either fail-count > 0 [1][0]
]

args: system/options/args
quick?: did find args "--quick" ;; skip the recycle loop

;;=============================================================================
;; Fixtures
;;=============================================================================

data: read/binary %src/rebol-extension.h ;; raw bytes, no decoding
random/seed 1
noise: make binary! 300000               ;; incompressible, more than one read of the buffer
loop 300000 [append noise random 255]
big: append/dup copy #{} "Hello Bzip2! " 100000 ;; compresses into a few hundred bytes

;;=============================================================================
group "Module surface"
;;=============================================================================

--test-- "module imported" [module? bzip2]
foreach name [version compress decompress make-encoder make-decoder write read][
	--test-- ajoin ["command " name] compose [command? get in bzip2 (to lit-word! name)]
]
;; The generated `_init` command registers the handle types and the method,
;; and is hidden afterwards.
--test-- "the generated _init command is hidden" [none? in bzip2 '_init]
--test-- "version is a non-empty string" [all [string? v: bzip2/version  not empty? v]]
print ["Bzip2 version:" bzip2/version]

;;=============================================================================
group "Method of the native compress and decompress"
;;=============================================================================

--test-- "round-trip"               [data = decompress compress data 'bzip2 'bzip2]
--test-- "empty binary round-trip"  [#{} = decompress compress #{} 'bzip2 'bzip2]
--test-- "empty string round-trip"  [#{} = decompress compress "" 'bzip2 'bzip2]
--test-- "decoded by the extension" [data = bzip2/decompress compress data 'bzip2]
--test-- "encoded by the extension" [data = decompress bzip2/compress data 'bzip2]
--test-- "the default level is 6, as of the command" [
	all [
		#{425A6836} = copy/part compress data 'bzip2 4
		(compress data 'bzip2) = bzip2/compress data
	]
]
--test-- "/level is passed through" [
	all [
		#{425A6831} = copy/part compress/level data 'bzip2 1 4
		#{425A6839} = copy/part compress/level data 'bzip2 9 4
	]
]

;;=============================================================================
group "compress"
;;=============================================================================

--test-- "the output has a bzip2 signature" [#{425A68} = copy/part bzip2/compress data 3]
repeat level 9 [
	--test-- ajoin ["level " level " round-trip"] [
		bin: bzip2/compress/level data level
		;; the 4th byte of the signature is the block size
		all [bin/4 = (48 + level)  data = bzip2/decompress bin]
	]
]
--test-- "the default level is 6"     [(bzip2/compress data) = bzip2/compress/level data 6]
--test-- "a too high level is clamped" [(bzip2/compress/level data 20) = bzip2/compress/level data 9]
--test-- "a too low level is clamped" [
	all [
		(bzip2/compress/level data 0)  = bzip2/compress/level data 1
		(bzip2/compress/level data -5) = bzip2/compress/level data 1
		(compress/level data 'bzip2 0) = bzip2/compress/level data 1
		(bzip2/write/finish bzip2/make-encoder/level 0 data) = bzip2/compress/level data 1
	]
]
--test-- "/part"                      ["abcde" = to string! bzip2/decompress bzip2/compress/part "abcdefghij" 5]
--test-- "/part longer than the input" ["abc"  = to string! bzip2/decompress bzip2/compress/part "abc" 100]
--test-- "the input index is used"    ["cde"   = to string! bzip2/decompress bzip2/compress skip "abcde" 2]
--test-- "incompressible input"       [noise = bzip2/decompress bzip2/compress noise]

;;=============================================================================
group "decompress"
;;=============================================================================

bin: bzip2/compress data
--test-- "output much larger than input" [big = bzip2/decompress bzip2/compress big]
--test-- "the input index is used"  [data = bzip2/decompress skip join #{0000} bin 2]
--test-- "/part"                    [data = bzip2/decompress/part join bin #{0000} length? bin]
--test-- "/size cuts the output"    [(copy/part data 20) = bzip2/decompress/size bin 20]
--test-- "/size larger than output" [data = bzip2/decompress/size bin 10 + length? data]
--test-- "/size 0"                  [#{} = bzip2/decompress/size bin 0]
--test-- "/size limit + 1 tells a cut output" [
	all [
		(length? data) = length? bzip2/decompress/size bin 1 + length? data
		(length? data) = length? bzip2/decompress/size bin length? data
	]
]
--rejects-- "/max, which was removed" [bzip2/decompress/max bin 100]
--rejects-- "negative /size"        [bzip2/decompress/size bin -1]
--rejects-- "garbage"               [bzip2/decompress #{425A683181E8FFFFFF}]
--rejects-- "truncated input"       [bzip2/decompress copy/part bin 1000]
--test-- "concatenated streams" [
	"AAABBB" = to string! bzip2/decompress join bzip2/compress "AAA" bzip2/compress "BBB"
]
--test-- "concatenated streams by the native" [
	"AAABBB" = to string! decompress join bzip2/compress "AAA" bzip2/compress "BBB" 'bzip2
]
--test-- "/size across concatenated streams" [
	"AAAB" = to string! bzip2/decompress/size join bzip2/compress "AAA" bzip2/compress "BBB" 4
]
--rejects-- "garbage after a stream" [bzip2/decompress join bin #{00}]

;;=============================================================================
group "Streaming encoder"
;;=============================================================================

--test-- "make-encoder returns a handle" [handle? enc: bzip2/make-encoder]
--test-- "the handle molds as an encoder" [did find mold enc "bzip2:enc:"]
--test-- "read without any input is none" [none? bzip2/read enc]
--test-- "write returns the handle"       [enc = bzip2/write enc "chunk-"]
--test-- "more writes and /finish" [
	bzip2/write enc "stream-"
	"chunk-stream-test" = to string! bzip2/decompress bzip2/write/finish enc "test"
]
--rejects-- "a write after /finish"       [bzip2/write enc "x"]
--test-- "finishing using none" [
	enc: bzip2/make-encoder
	bzip2/write enc data
	data = bzip2/decompress bzip2/write enc none
]
--test-- "read in the middle of the stream" [
	enc: bzip2/make-encoder
	bzip2/write enc "read-"
	part1: bzip2/read enc
	part2: bzip2/write/finish enc "path"
	"read-path" = to string! bzip2/decompress join part1 part2
]
--test-- "a repeated read is empty" [
	enc: bzip2/make-encoder
	bzip2/write enc "Hello"
	part1: bzip2/read enc
	all [
		empty? bzip2/read enc
		"Hello" = to string! bzip2/decompress join part1 bzip2/write/finish enc #{}
	]
]
--test-- "output larger than the buffer" [
	enc: bzip2/make-encoder
	bzip2/write enc "X"
	bzip2/write enc noise
	part1: bzip2/read enc
	(join #{58} noise) = bzip2/decompress join part1 bzip2/write/finish enc #{}
]
--test-- "write/flush returns the pending output" [
	enc: bzip2/make-encoder
	part1: bzip2/write/flush enc "flush-"
	part2: bzip2/write/flush enc "twice-"
	part3: bzip2/write/finish enc "end"
	all [
		binary? part1  not empty? part1
		"flush-twice-end" = to string! bzip2/decompress rejoin [part1 part2 part3]
	]
]
--test-- "write/flush/finish finishes the stream" [
	enc: bzip2/make-encoder
	"both" = to string! bzip2/decompress bzip2/write/flush/finish enc "both"
]
--test-- "read with more output than buffer space" [
	;; Small writes keep the buffer small, while a 900k block is pending.
	enc: bzip2/make-encoder/level 9
	pos: noise
	while [not tail? pos][
		bzip2/write enc copy/part pos 10000
		pos: skip pos 10000
	]
	part1: bzip2/read enc
	noise = bzip2/decompress join part1 bzip2/write/finish enc #{}
]
--test-- "the default level is 6" [
	(bzip2/compress data) = bzip2/write/finish bzip2/make-encoder data
]
--test-- "make-encoder/level" [
	(bzip2/compress/level data 1) = bzip2/write/finish bzip2/make-encoder/level 1 data
]

;;=============================================================================
group "Streaming decoder"
;;=============================================================================

--test-- "make-decoder returns a handle" [handle? dec: bzip2/make-decoder]
--test-- "the handle molds as a decoder" [did find mold dec "bzip2:dec:"]
--test-- "write and read" [
	bzip2/write dec bin
	data = bzip2/read dec
]
--test-- "a write after the end of a stream starts the next one" [
	bzip2/write dec bzip2/compress "next"
	"next" = to string! bzip2/read dec
]
--test-- "concatenated streams in one write" [
	dec: bzip2/make-decoder
	bzip2/write dec join bzip2/compress "AAA" bzip2/compress "BBB"
	"AAABBB" = to string! bzip2/read dec
]
--test-- "concatenated streams split at every position" [
	two: join bzip2/compress "first-" bzip2/compress "second"
	bad: none
	repeat cut (length? two) - 1 [
		dec: bzip2/make-decoder
		bzip2/write dec copy/part two cut
		bzip2/write dec skip two cut
		unless "first-second" = to string! bzip2/read dec [bad: cut]
	]
	any [none? bad  reform ["failed when split at" bad]]
]
--rejects-- "garbage after a stream" [bzip2/write bzip2/make-decoder join bin #{00}]
--test-- "write/finish returns the output" [data = bzip2/write/finish bzip2/make-decoder bin]
--test-- "output much larger than input"   [big = bzip2/write/finish bzip2/make-decoder bzip2/compress big]
--test-- "input split at every position" [
	small: bzip2/compress "split-decode-test"
	bad: none
	repeat cut (length? small) - 1 [
		dec: bzip2/make-decoder
		bzip2/write dec copy/part small cut
		bzip2/write dec skip small cut
		unless "split-decode-test" = to string! bzip2/read dec [bad: cut]
	]
	any [none? bad  reform ["failed when split at" bad]]
]
--rejects-- "garbage" [bzip2/write bzip2/make-decoder "this is not bzip2"]

;;=============================================================================
group "Compress and decompress a file in chunks"
;;=============================================================================

--test-- "chunked round-trip" [
	enc: bzip2/make-encoder
	out: copy #{}
	src: open/read %src/rebol-extension.h
	while [not empty? chunk: copy/part src 65536][
		bzip2/write enc chunk
		append out bzip2/read enc
	]
	close src
	append out bzip2/write enc none
	dec: bzip2/make-decoder
	while [not tail? out][
		bzip2/write dec copy/part out 1000
		out: skip out 1000
	]
	data = bzip2/read dec
]

;;=============================================================================
group "Invalid handles"
;;=============================================================================

--rejects-- "write to a handle of another type"  [bzip2/write binary #{} "x"]
--rejects-- "read from a handle of another type" [bzip2/read binary #{}]
enc: bzip2/make-encoder
bzip2/write enc "x"
release enc
--rejects-- "write to a released encoder"  [bzip2/write enc "x"]
--rejects-- "read from a released encoder" [bzip2/read enc]

;;=============================================================================
group "Repeated use and recycling"
;;=============================================================================

either quick? [
	--skip-- "100 unfinished codecs with a recycle between them (--quick)"
][
	--test-- "100 unfinished codecs with a recycle between them" [
		loop 100 [
			enc: bzip2/make-encoder
			bzip2/write enc "unfinished"
			dec: bzip2/make-decoder
			bzip2/write dec copy/part bin 100
			recycle
		]
		true
	]
]

summary
