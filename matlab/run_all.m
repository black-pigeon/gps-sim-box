function run_all(group)
% Portable MATLAB R2020b entry point. Tests do not access hardware.
if nargin==0, group='gps'; end
here=fileparts(mfilename('fullpath'));
addpath(here, fullfile(here,'tests'));
switch group
    case 'gps'
        test_gps();
        test_orbit();
        test_rinex_invalid();
        test_range();
        test_synth();
    otherwise
        error('gnss:UnsupportedTestGroup','Test group is not implemented: %s',group);
end
end
