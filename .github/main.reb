Rebol [
	purpose: "Specification for the Rebol-Bzip2 CI workflow"
]

name: "Rebol-Bzip2 CI"
nest: %Rebol-Bzip2.nest
on: [
	push pull_request [branches: [main]]
]
jobs: [
	windows [runs-on: windows-2022 arch: [x64 x86 arm64]]
	linux   [arch: [x64 x86]]
	macos   [arch: [x64 arm64] if-rule: manual]
]
steps: [
	install "32bit gcc and valgrind" [gcc-multilib valgrind] only linux
	cache  @bzip2
	lib    "Static Bzip2 library @ARCH@" %cmake-bzip2-@ARCH@
	build  "Rebol/Bzip2 extension @ARCH@" %bzip2-@ARCH@.rebx %bzip2-@OS@-@ARCH@.rebx
	test   %ci-test.r3 skip [windows-arm64 linux-x86]
	run    "Valgrind test" "valgrind --error-exitcode=1 --leak-check=no ./siskin --script ci-test.r3 --quick" only linux-x64
	upload %*.rebx*
]
