if {$argc != 4} { error "usage: xsct gen_dt.tcl <xsa> <dt-repo> <output> <board-dtsi>" }
lassign $argv xsa repo out dtsi
file mkdir $out
hsi::open_hw_design $xsa
hsi::set_repo_path $repo
hsi::create_sw_design e200_linux -os device_tree -proc ps7_cortexa9_0
hsi::generate_bsp -dir $out
file copy -force $dtsi [file join $out system-user.dtsi]
set top [open [file join $out system-top.dts] a]
puts $top {#include "system-user.dtsi"}
close $top
exit
