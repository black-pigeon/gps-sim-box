if {$argc != 2} { error {usage: export-bitstream.tcl <routed-dcp> <output.bit>} }
open_checkpoint [lindex $argv 0]
foreach ref {e200_gnss_regs e200_clock_control} {
    if {[llength [get_cells -quiet -hier -filter "ORIG_REF_NAME == $ref || REF_NAME == $ref"]] != 1} {
        error "missing or ambiguous $ref"
    }
}
foreach delay {max min} {
    set path [get_timing_paths -delay_type $delay -max_paths 1]
    if {[llength $path] != 1 || [get_property SLACK $path] < 0.0} {
        error "routed timing failed: $delay"
    }
}
write_bitstream [lindex $argv 1]
