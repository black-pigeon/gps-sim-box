function iq = synth_float(cfg,start_sample,count,events)
%SYNTH_FLOAT Short, unfiltered single-satellite complex reference block.
% Caller supplies already-scheduled navigation signs. This primitive alone
% is not a complete navigation message or a positioning scenario.
% Integer Hz rates are reduced exactly. Fractional Hz rates require explicit
% code_rate_ratio/carrier_rate_ratio=[numerator denominator] cycles/sample.
% This bounded reference rejects products above 2^52; it is not a long-run NCO.
required={'sample_rate','code_hz','code_phase_chips','carrier_hz', ...
    'carrier_phase_cycles','amplitude'};
for k=1:numel(required)
    name=required{k};
    if ~isfield(cfg,name) || ~isscalar(cfg.(name)) || ~isreal(cfg.(name)) || ~isfinite(cfg.(name))
        error('gnss:SynthConfig','Invalid configuration field: %s',name);
    end
end
if cfg.sample_rate<=0 || cfg.code_hz<0 || cfg.amplitude<0 ...
        || ~isscalar(start_sample) || ~isreal(start_sample) || double(start_sample)<0 ...
        || ~isfinite(double(start_sample)) || double(start_sample)~=fix(double(start_sample)) ...
        || ~isscalar(count) || ~isreal(count) || ~isfinite(count) || count<1 || count~=fix(count) ...
        || count>1e7 || double(start_sample)>flintmax-count
    error('gnss:SynthConfig','Invalid rates, sample index, amplitude or block length');
end
if ~isstruct(events) || ~isscalar(events) || ~all(isfield(events,{'sample','sign','end_sample'}))
    error('gnss:SymbolEvents','Expected bounded symbol events');
end
at=double(events.sample(:)');signs=double(events.sign(:)');
first=double(start_sample);last=first+count-1;
ending=double(events.end_sample);
if isempty(at) || ~isreal(at) || ~isreal(signs) || ~isreal(ending) ...
        || numel(at)~=numel(signs) || any(~isfinite(at)) ...
        || any(at<0 | at>flintmax | at~=fix(at)) || any(diff(at)<=0) ...
        || any(signs~=1 & signs~=-1) || ~isscalar(ending) || ~isfinite(ending) ...
        || ending~=fix(ending) || ending<=at(end) || ending>flintmax ...
        || at(1)>first || last>=ending
    error('gnss:SymbolEvents','Invalid, unordered or insufficient symbol coverage');
end
samples=first+(0:count-1);
code=gnss.gps_ca(cfg.prn);
[code_turns,code_fraction]=rational_phase(cfg,'code',samples);
initial=mod(cfg.code_phase_chips,1023);
chip=mod(code_turns+floor(initial)+floor(code_fraction+mod(initial,1)),1023)+1;
data=zeros(1,count);
for k=1:numel(at)
    if k<numel(at),stop=at(k+1);else,stop=ending;end
    data(samples>=at(k) & samples<stop)=signs(k);
end
[~,carrier_fraction]=rational_phase(cfg,'carrier',samples);
phase=mod(mod(cfg.carrier_phase_cycles,1)+carrier_fraction,1);
iq=cfg.amplitude*(1-2*double(code(chip))).*data.*exp(2i*pi*phase);
end

function [turns,fraction]=rational_phase(cfg,kind,samples)
rate=cfg.([kind '_hz']);key=[kind '_rate_ratio'];
if isfield(cfg,key)
    ratio=cfg.(key);
    ratio=ratio(:);
    if ~isnumeric(ratio) || ~isreal(ratio) || numel(ratio)~=2 ...
            || any(~isfinite(ratio)) || any(ratio~=fix(ratio))
        error('gnss:SynthRatio','Expected integer numerator and denominator');
    end
    numerator=double(ratio(1));denominator=double(ratio(2));
else
    if rate~=fix(rate) || cfg.sample_rate~=fix(cfg.sample_rate)
        error('gnss:SynthRatio','Fractional Hz rates require an explicit sample-rate ratio');
    end
    numerator=rate;denominator=cfg.sample_rate;
end
if denominator<=0 || abs(numerator)>2^52 || denominator>2^52 ...
        || abs(numerator/denominator*cfg.sample_rate-rate)>4*eps(max(1,abs(rate)))
    error('gnss:SynthRatio','Invalid ratio or inconsistent Hz rate');
end
divisor=gcd(abs(numerator),denominator);
numerator=numerator/divisor;denominator=denominator/divisor;
products=samples*abs(numerator);
if any(products>2^52)
    error('gnss:SynthPrecision','Absolute index exceeds exact reference phase arithmetic');
end
integer=uint64(products);den=uint64(denominator);
turns=sign(numerator)*double(idivide(integer,den,'floor'));
fraction=sign(numerator)*double(rem(integer,den))/denominator;
end
