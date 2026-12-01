.section .rodata
 .global _uprog_table
_uprog_table:
 .quad _uprog_sh_start
 .quad _uprog_sh_end
 .asciz "sh"
 .balign 8
 .global _uprog_sh_start
_uprog_sh_start:
 .incbin "user-flat/sh.bin"
 .global _uprog_sh_end
_uprog_sh_end:
 .balign 8
 .quad _uprog_hi_start
 .quad _uprog_hi_end
 .asciz "hi"
 .balign 8
 .global _uprog_hi_start
_uprog_hi_start:
 .incbin "user-flat/hi.bin"
 .global _uprog_hi_end
_uprog_hi_end:
 .balign 8
 .quad _uprog_spin_start
 .quad _uprog_spin_end
 .asciz "spin"
 .balign 8
 .global _uprog_spin_start
_uprog_spin_start:
 .incbin "user-flat/spin.bin"
 .global _uprog_spin_end
_uprog_spin_end:
 .balign 8
 .quad _uprog_badecall_start
 .quad _uprog_badecall_end
 .asciz "badecall"
 .balign 8
 .global _uprog_badecall_start
_uprog_badecall_start:
 .incbin "user-flat/badecall.bin"
 .global _uprog_badecall_end
_uprog_badecall_end:
 .balign 8
 .quad _uprog_bufstorm_start
 .quad _uprog_bufstorm_end
 .asciz "bufstorm"
 .balign 8
 .global _uprog_bufstorm_start
_uprog_bufstorm_start:
 .incbin "user-flat/bufstorm.bin"
 .global _uprog_bufstorm_end
_uprog_bufstorm_end:
 .balign 8
 .quad _uprog_badaccess_start
 .quad _uprog_badaccess_end
 .asciz "badaccess"
 .balign 8
 .global _uprog_badaccess_start
_uprog_badaccess_start:
 .incbin "user-flat/badaccess.bin"
 .global _uprog_badaccess_end
_uprog_badaccess_end:
 .balign 8
 .quad _uprog_memcap_start
 .quad _uprog_memcap_end
 .asciz "memcap"
 .balign 8
 .global _uprog_memcap_start
_uprog_memcap_start:
 .incbin "user-flat/memcap.bin"
 .global _uprog_memcap_end
_uprog_memcap_end:
 .balign 8
 .quad _uprog_bench_start
 .quad _uprog_bench_end
 .asciz "bench"
 .balign 8
 .global _uprog_bench_start
_uprog_bench_start:
 .incbin "user-flat/bench.bin"
 .global _uprog_bench_end
_uprog_bench_end:
 .balign 8
 .quad _uprog_lottery_test_start
 .quad _uprog_lottery_test_end
 .asciz "lottery_test"
 .balign 8
 .global _uprog_lottery_test_start
_uprog_lottery_test_start:
 .incbin "user-flat/lottery_test.bin"
 .global _uprog_lottery_test_end
_uprog_lottery_test_end:
 .balign 8
 .quad _uprog_stride_test_start
 .quad _uprog_stride_test_end
 .asciz "stride_test"
 .balign 8
 .global _uprog_stride_test_start
_uprog_stride_test_start:
 .incbin "user-flat/stride_test.bin"
 .global _uprog_stride_test_end
_uprog_stride_test_end:
 .balign 8
 .quad _uprog_cowpair_start
 .quad _uprog_cowpair_end
 .asciz "cowpair"
 .balign 8
 .global _uprog_cowpair_start
_uprog_cowpair_start:
 .incbin "user-flat/cowpair.bin"
 .global _uprog_cowpair_end
_uprog_cowpair_end:
 .balign 8
 .quad _uprog_echo_start
 .quad _uprog_echo_end
 .asciz "echo"
 .balign 8
 .global _uprog_echo_start
_uprog_echo_start:
 .incbin "user-flat/echo.bin"
 .global _uprog_echo_end
_uprog_echo_end:
 .balign 8
 .quad _uprog_zerocopy_start
 .quad _uprog_zerocopy_end
 .asciz "zerocopy"
 .balign 8
 .global _uprog_zerocopy_start
_uprog_zerocopy_start:
 .incbin "user-flat/zerocopy.bin"
 .global _uprog_zerocopy_end
_uprog_zerocopy_end:
 .balign 8
 .quad _uprog_fsstress_start
 .quad _uprog_fsstress_end
 .asciz "fsstress"
 .balign 8
 .global _uprog_fsstress_start
_uprog_fsstress_start:
 .incbin "user-flat/fsstress.bin"
 .global _uprog_fsstress_end
_uprog_fsstress_end:
 .balign 8
 .quad _uprog_cat_start
 .quad _uprog_cat_end
 .asciz "cat"
 .balign 8
 .global _uprog_cat_start
_uprog_cat_start:
 .incbin "user-flat/cat.bin"
 .global _uprog_cat_end
_uprog_cat_end:
 .balign 8
 .quad _uprog_crashtest_start
 .quad _uprog_crashtest_end
 .asciz "crashtest"
 .balign 8
 .global _uprog_crashtest_start
_uprog_crashtest_start:
 .incbin "user-flat/crashtest.bin"
 .global _uprog_crashtest_end
_uprog_crashtest_end:
 .balign 8
 .quad 0
 .quad 0
