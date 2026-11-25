function validity=lnav_interval(validity,weeks)
% Caller-declared applicability, not an inference of physical freshness.
if nargin<2,weeks=[];end
if ~isstruct(validity) || ~isscalar(validity) ...
        || ~all(isfield(validity,{'start_time','end_time'}))
    error('gnss:LnavValidity','Explicit page validity interval required');
end
for key={'start_time','end_time'}
    t=validity.(key{1});
    week=lnav_number(t,'week',0,1e6,true);
    tow=lnav_number(t,'tow',0,604800,false);
    if tow>=604800,error('gnss:LnavValidity','Use normalized GPST');end
    validity.(key{1})=gnss.gps_time(week,tow);
end
start=validity.start_time;last=validity.end_time;
if (last.week-start.week)*604800+last.tow-start.tow<=0
    error('gnss:LnavValidity','Empty or reversed page validity');
end
% Conservatively limit full week differences to 127, avoiding the modulo
% 256 half-cycle ambiguity throughout the entire declared interval.
if any(abs(weeks-start.week)>127) || any(abs(weeks-last.week)>127)
    error('gnss:LnavValidity','Eight-bit week ambiguous within validity interval');
end
end
