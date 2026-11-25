function report=test_lnav_constraints()
% Valid CEI epochs, L2 codes and IODC/fit combinations, per IS-GPS-200N.
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
records=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));
e=records(1);e.week=2190;e.toc_week=2190;e.toe=518400;e.toc=518400;
e.iode=45;e.iodc=301;e.code_l2=2;
t=gnss.gps_time(2190,518400);
opts=struct('fit_flag',0,'aodo',0,'alert',0,'anti_spoof',0,'integrity',0);
failures={};checks=0;
bad=e;bad.toc=bad.toe+16;check(@() gnss.gps_quantize(bad),'different toe/toc');
bad=e;bad.toc=bad.toe+1;check(@() gnss.gps_quantize(bad),'epoch mismatch hidden by rounding');
bad=e;bad.toc_week=bad.week+1;check(@() gnss.gps_quantize(bad),'different epoch weeks');
for code=[0 3]
    bad=e;bad.code_l2=code;check(@() gnss.gps_quantize(bad),sprintf('invalid L2 code %d',code));
end
for iodc=[504 511 752 767 1008 1020]
    bad=e;bad.iodc=iodc;bad.iode=mod(iodc,256);
    check(@() gnss.gps_quantize(bad),sprintf('reserved IODC %d',iodc));
end
for iodc=[240 247 248 255 496 497 503 1021 1023]
    bad=e;bad.iodc=iodc;bad.iode=mod(iodc,256);
    check(@() gnss.gps_lnav_ephemeris(bad,t,opts,0),sprintf('IODC %d requires extended fit',iodc));
end
assert(isempty(failures),strjoin(failures,', '));
% Adjacent permitted values must survive; extended fit is valid for either group.
valid_combinations=0;
for iodc=[0 239 240 247 248 255 256 495 496 497 503 512 751 768 1007 1021 1023]
    trial=e;trial.iodc=iodc;trial.iode=mod(iodc,256);
    for fit=double(trial.iode>=240):1
        valid=opts;valid.fit_flag=fit;
        gnss.gps_lnav_ephemeris(trial,t,valid,0);
        valid_combinations=valid_combinations+1;
    end
end
for code=[1 2]
    trial=e;trial.code_l2=code;gnss.gps_quantize(trial);
end
fprintf('LNAV constraints: %d invalid combinations rejected; valid IODC/L2 boundaries passed\n',checks);
report=struct('invalid_combinations_rejected',checks, ...
    'valid_iodc_fit_combinations',valid_combinations,'valid_l2_codes',[1 2]);

    function check(f,label)
        checks=checks+1;rejected=false;
        try,f();catch ex,rejected=startsWith(ex.identifier,'gnss:');end
        if ~rejected,failures{end+1}=label;end %#ok<AGROW>
    end
end
