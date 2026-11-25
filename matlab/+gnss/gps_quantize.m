function [q,back,meta] = gps_quantize(e)
%GPS_QUANTIZE LNAV broadcast integers and their physical readback.
% IS-GPS-200N Tables 20-I/20-III. Nearest, ties away from zero.
% Angles enter/leave in radians; only angle-rate/orbit-angle fields use pi.
% Fit/AODO and transmission-week bits are deliberately not inferred here.
if ~isstruct(e) || ~isscalar(e),error('gnss:Quantize','Expected one ephemeris');end
layout={ ...
 'tgd',8,true,2^-31;'toc',16,false,16; ...
 'af2',8,true,2^-55;'af1',16,true,2^-43;'af0',22,true,2^-31; ...
 'crs',16,true,2^-5;'deltan',16,true,pi*2^-43;'m0',32,true,pi*2^-31; ...
 'cuc',16,true,2^-29;'ecc',32,false,2^-33;'cus',16,true,2^-29; ...
 'sqrta',32,false,2^-19;'toe',16,false,16;'cic',16,true,2^-29; ...
 'omg0',32,true,pi*2^-31;'cis',16,true,2^-29;'inc0',32,true,pi*2^-31; ...
 'crc',16,true,2^-5;'aop',32,true,pi*2^-31;'omgdot',24,true,pi*2^-43; ...
 'idot',14,true,pi*2^-43};
q=struct();back=e;description=struct([]);
for k=1:size(layout,1)
    key=layout{k,1};width=layout{k,2};signed=layout{k,3};scale=layout{k,4};
    value=scalar(e,key);
    lo=-double(signed)*2^(width-1);hi=2^(width-double(signed))-1;
    integer=round(value/scale);
    if integer<lo || integer>hi
        error('gnss:QuantizeRange','Field %s exceeds its broadcast width',key);
    end
    q.(key)=integer;back.(key)=integer*scale;
    row=struct('name',key,'bits',width,'signed',signed,'lsb',scale, ...
        'input',value,'integer',integer,'readback',back.(key),'error',back.(key)-value);
    if isempty(description),description=row;else,description(end+1)=row;end %#ok<AGROW>
end
discrete={'svid',1,32;'week',0,1e6;'toc_week',0,1e6; ...
    'iode',0,255;'iodc',0,1023;'code_l2',0,3;'l2_pflag',0,1;'health',0,63};
for k=1:size(discrete,1)
    key=discrete{k,1};value=scalar(e,key);
    if value~=fix(value) || value<discrete{k,2} || value>discrete{k,3}
        error('gnss:QuantizeRange','Invalid discrete field: %s',key);
    end
    q.(key)=value;
end
if e.toe<0 || e.toe>604784 || e.toc<0 || e.toc>604784 ...
        || back.toe>604784 || back.toc>604784 || abs(e.week-e.toc_week)>1 ...
        || e.ecc<0 || e.ecc>.03 || back.ecc>.03 ...
        || e.sqrta<2530 || e.sqrta>=8192 ...
        || e.omgdot/pi < -6.33e-7 || e.omgdot>0
    error('gnss:QuantizeRange','Input outside supported LNAV physical range');
end
if mod(q.iodc,256)~=q.iode
    error('gnss:QuantizeIssue','IODE must match the low eight IODC bits');
end
% One CEI uses the same complete epoch for clock and orbit (20.3.4.4).
if e.week~=e.toc_week || e.toe~=e.toc
    error('gnss:QuantizeEpoch','Clock and orbit reference epochs must match');
end
% Table 20-XII, note 6: these ten-bit values are reserved.
if (q.iodc>=504 && q.iodc<=511) || (q.iodc>=752 && q.iodc<=767) ...
        || (q.iodc>=1008 && q.iodc<=1020)
    error('gnss:QuantizeIssue','Reserved IODC value');
end
if q.code_l2~=1 && q.code_l2~=2
    error('gnss:QuantizeRange','Code on L2 must be 01 or 10 (20.3.3.3.1.2)');
end
ura=scalar(e,'ura');bounds=[2.4 3.4 4.85 6.85 9.65 13.65 24 48 96 192 384 768 1536 3072 6144];
if ura==-1 || ura>6144
    q.ura_index=15;
elseif ura<=0
    error('gnss:QuantizeRange','URA must be positive metres or -1 for unknown');
else
    q.ura_index=find(ura<=bounds,1)-1;
end
meta=struct('rounding','nearest_ties_away_from_zero','fields',description, ...
    'ura_input_m',ura,'ura_index',q.ura_index,'fit_interval_inferred',false);
end

function value=scalar(e,key)
if ~isfield(e,key) || ~isnumeric(e.(key)) || ~isscalar(e.(key)) ...
        || ~isreal(e.(key)) || ~isfinite(e.(key))
    error('gnss:Quantize','Missing or invalid field: %s',key);
end
value=double(e.(key));
end
