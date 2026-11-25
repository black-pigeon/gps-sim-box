function q=gps_lnav_lookup(stream,signal_time)
%GPS_LNAV_LOOKUP Navigation and C/A phase from satellite signal time.
% Pass range_model.signal_time directly: no extra clock correction here.
fields={'schema','start_time','end_time','bits','signs'};
if ~isstruct(stream) || ~isscalar(stream) || ~all(isfield(stream,fields)) ...
        || ~isequal(stream.schema,1) || ~isvector(stream.bits) || isempty(stream.bits) ...
        || ~isvector(stream.signs) || numel(stream.bits)~=numel(stream.signs) ...
        || mod(numel(stream.bits),1500)~=0 || numel(stream.bits)>360000
    error('gnss:LnavStream','Invalid bounded navigation stream');
end
t=gnss.gps_time(signal_time.week,signal_time.tow);
start=gnss.gps_time(stream.start_time.week,stream.start_time.tow);
ending=gnss.gps_time(stream.end_time.week,stream.end_time.tow);
duration=(ending.week-start.week)*604800+ending.tow-start.tow;
if duration~=numel(stream.bits)/50
    error('gnss:LnavStream','Navigation horizon disagrees with bit count');
end
milliseconds=((t.week-start.week)*604800+(t.tow-start.tow))*1000;
limit=numel(stream.bits)*20;
% Enforce coverage before any boundary repair; never pull outside times in.
if t.week<start.week || (t.week==start.week && t.tow<start.tow) ...
        || t.week>ending.week || (t.week==ending.week && t.tow>=ending.tow)
    error('gnss:LnavCoverage','Signal time is outside the navigation stream');
end
milliseconds=max(0,min(milliseconds,limit-eps(limit)));
% Repair only rounding at representable GPST millisecond boundaries.
% At full-week TOW this is <1 ns, far below a candidate SDR sample period.
tolerance=4*eps(max([1 abs(t.tow) abs(start.tow)]))*1000 ...
    +4*eps(max(1,abs(milliseconds)));
nearest=round(milliseconds);
% A valid last instant must not be rounded into the excluded endpoint.
if nearest<limit && abs(milliseconds-nearest)<=tolerance,milliseconds=nearest;end
epoch=floor(milliseconds);index=floor(epoch/20);
bit=stream.bits(index+1);sign=stream.signs(index+1);
if ~isnumeric(bit) || ~isreal(bit) || ~ismember(bit,[0 1]) ...
        || ~isnumeric(sign) || ~isreal(sign) || double(sign)~=1-2*double(bit)
    error('gnss:LnavStream','Invalid bit/sign at requested time');
end
q=struct('bit_index',index,'bit',bit,'sign',sign,'code_epoch',epoch, ...
    'code_phase_chips',(milliseconds-epoch)*1023,'signal_time',t);
end
