function [ephemerides,header] = read_rinex_nav(path)
%READ_RINEX_NAV Strict GPS-only RINEX 2 navigation reader.
% Calendar fields in this format are GPST, not UTC. No leap-second addition.
% Optional header records remain [] when absent; future leap events and
% almanac data are not present in this format and are never fabricated.
fid=fopen(path,'r');
if fid<0,error('gnss:InputFile','Cannot open navigation file: %s',path);end
cleanup=onCleanup(@() fclose(fid));
line=fgetl(fid);
if ~ischar(line) || numel(line)<61
    error('gnss:RinexFormat','Truncated navigation header');
end
version=str2double(line(1:9));
if ~isreal(version) || ~isfinite(version) || version<2 || version>=3 || ~contains(line,'NAVIGATION')
    error('gnss:RinexFormat','Only GPS RINEX 2 navigation files are supported');
end
header_done=false;
header=struct('schema',1,'version',version,'source_path',char(path), ...
    'ion_alpha',[],'ion_beta',[],'utc',[],'leap_seconds',[]);
for k=1:1000
    if numel(line)<60,error('gnss:RinexHeader','Truncated header record');end
    label=strtrim(line(61:end));
    if strcmp(label,'END OF HEADER'),header_done=true;break;end
    header=header_record(header,line,label);
    line=fgetl(fid); if ~ischar(line),break;end
end
if ~header_done,error('gnss:RinexHeader','Missing END OF HEADER');end
ephemerides=struct([]);
while true
    line=fgetl(fid);
    if ~ischar(line),break;end
    if isempty(strtrim(line)),continue;end
    if numel(line)<79,error('gnss:RinexRecord','Truncated clock line');end
    calendar=sscanf(line(1:22),'%f');
    if numel(calendar)~=7 || any(~isfinite(calendar))
        error('gnss:RinexRecord','Invalid PRN or epoch');
    end
    e=struct(); e.svid=calendar(1);
    if e.svid~=fix(e.svid) || e.svid<1 || e.svid>32
        error('gnss:RinexRecord','Unsupported GPS PRN');
    end
    if any(calendar(2:6)~=fix(calendar(2:6))) || calendar(2)<0 || calendar(2)>99 ...
            || calendar(3)<1 || calendar(3)>12 || calendar(4)<1 || calendar(4)>31 ...
            || calendar(5)<0 || calendar(5)>23 || calendar(6)<0 || calendar(6)>59 ...
            || calendar(7)<0 || calendar(7)>=60
        error('gnss:RinexRecord','Invalid navigation calendar fields');
    end
    year=calendar(2); if year<80,year=2000+year;else,year=1900+year;end
    requested=[year;calendar(3:7)]';
    dn=datenum(requested); normalized=datevec(dn);
    if any(normalized(1:5)~=requested(1:5)) || abs(normalized(6)-requested(6))>1e-5
        error('gnss:RinexRecord','Invalid navigation calendar date');
    end
    total=(dn-datenum(1980,1,6))*86400;
    % datenum's finite precision is below a microsecond for these dates.
    toc=gnss.gps_time(0,round(total*1e5)/1e5);
    e.toc_week=toc.week; e.toc=toc.tow;
    clock=fields(line,23,3,false);
    e.af0=clock(1);e.af1=clock(2);e.af2=clock(3);
    orbit=zeros(7,4);
    for row=1:7
        line=fgetl(fid);
        if ~ischar(line),error('gnss:RinexRecord','Truncated orbit block');end
        orbit(row,:)=fields(line,4,4,row==7);
    end
    names={'iode','crs','deltan','m0';'cuc','ecc','cus','sqrta'; ...
        'toe','cic','omg0','cis';'inc0','crc','aop','omgdot'; ...
        'idot','code_l2','week','l2_pflag';'ura','health','tgd','iodc'; ...
        'transmission','fit_hours','spare1','spare2'};
    for row=1:7
        for col=1:4,e.(names{row,col})=orbit(row,col);end
    end
    if e.week~=fix(e.week) || abs(e.week-e.toc_week)>1 ...
            || e.toe<0 || e.toe>=604800 || e.sqrta<=0 || e.ecc<0 || e.ecc>=1
        error('gnss:RinexRecord','Invalid GPS orbit parameters');
    end
    if isempty(ephemerides)
        ephemerides=e;
    else
        ephemerides(end+1)=e; %#ok<AGROW>
    end
end
if isempty(ephemerides),error('gnss:RinexEmpty','No GPS records found');end
end

function h=header_record(h,line,label)
switch label
    case {'ION ALPHA','ION BETA'}
        key='ion_alpha';if strcmp(label,'ION BETA'),key='ion_beta';end
        if ~isempty(h.(key)),error('gnss:RinexHeader','Duplicate %s',label);end
        values=zeros(1,4);
        for k=1:4,values(k)=header_number(line(3+12*(k-1):14+12*(k-1)));end
        h.(key)=values;
    case 'DELTA-UTC: A0,A1,T,W'
        if ~isempty(h.utc),error('gnss:RinexHeader','Duplicate UTC record');end
        a0=header_number(line(4:22));a1=header_number(line(23:41));
        tot=header_number(line(42:50));week=header_number(line(51:59));
        if tot~=fix(tot) || tot<0 || tot>=604800 || week~=fix(week) || week<0 || week>1e6
            error('gnss:RinexHeader','Invalid full UTC week or reference time');
        end
        h.utc=struct('a0',a0,'a1',a1,'tot',tot,'week',week);
    case 'LEAP SECONDS'
        if ~isempty(h.leap_seconds),error('gnss:RinexHeader','Duplicate leap record');end
        value=header_number(line(1:6));
        if value~=fix(value) || value < -128 || value>127
            error('gnss:RinexHeader','Invalid leap seconds');
        end
        h.leap_seconds=value;
end
end

function value=header_number(text)
token=strrep(strrep(strtrim(text),'D','E'),'d','E');
if isempty(regexp(token,'^[+-]?(\d+(\.\d*)?|\.\d+)([Ee][+-]?\d+)?$','once'))
    error('gnss:RinexHeader','Invalid header number syntax');
end
value=str2double(token);
if ~isreal(value) || ~isfinite(value),error('gnss:RinexHeader','Non-finite header number');end
end

function values=fields(line,first,count,optional)
values=nan(1,count);
for k=1:count
    start=first+(k-1)*19; last=start+18;
    if numel(line)<last,line=[line repmat(' ',1,last-numel(line))];end
    text=strrep(strrep(line(start:last),'D','E'),'d','E');
    token=strtrim(text);
    if isempty(token) && optional,continue;end
    if isempty(regexp(token,'^[+-]?(\d+(\.\d*)?|\.\d+)([Ee][+-]?\d+)?$','once'))
        error('gnss:RinexRecord','Invalid navigation number syntax');
    end
    value=str2double(text);
    if ~isreal(value) || ~isfinite(value)
        error('gnss:RinexRecord','Non-finite or missing navigation field');
    end
    values(k)=value;
end
end
