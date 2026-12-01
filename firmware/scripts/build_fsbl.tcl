if {$argc != 3} { error "usage: xsct build_fsbl.tcl <xsa> <embeddedsw-repo> <output>" }
lassign $argv xsa repo out
file mkdir $out
hsi::open_hw_design $xsa
hsi::set_repo_path $repo
hsi::create_sw_design e200_fsbl -proc ps7_cortexa9_0 -os standalone
hsi::add_library xilffs
hsi::add_library xilrsa
hsi::generate_app -dir $out -app zynq_fsbl
exit
