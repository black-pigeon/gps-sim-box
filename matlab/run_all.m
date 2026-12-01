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
        header_report=test_rinex_header();
        test_range();
        test_synth();
        report=struct('schema',1,'matlab_version',version, ...
            'generated_at_local',datestr(now,30));
        report.quantization=test_quantize();
        report.word=test_lnav_word();
        report.ephemeris=test_lnav_ephemeris();
        report.constraints=test_lnav_constraints();
        report.frames=test_lnav_frame();
        report.stream=test_lnav_stream();
        report.rinex_header=header_report;
        report.semantic_pages=test_lnav_semantic();
        report.ps_navigation=test_ps_navigation();
        report.ps_lnav=test_ps_lnav();
        report.ps_orbit=test_ps_orbit();
        report.ps_scene=test_ps_scene();
        root=fileparts(here);
        ref=jsondecode(fileread(fullfile(root,'build/reference/gps-reference.json')));
        report.reference=ref.provenance;report.fixture_sha256=ref.fixture_sha256;
        out=fullfile(root,'artifacts/m1');if ~exist(out,'dir'),mkdir(out);end
        fid=fopen(fullfile(out,'gps-navigation-comparison.json'),'w');
        assert(fid>=0);cleanup=onCleanup(@() fclose(fid));
        fprintf(fid,'%s\n',jsonencode(report));
    case 'bds'
        test_bds_time();
        test_bds_b1i();
        test_bds_d1();
    otherwise
        error('gnss:UnsupportedTestGroup','Test group is not implemented: %s',group);
end
end
