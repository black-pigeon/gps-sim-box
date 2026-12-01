function result = bds_time(source, week, tow)
%BDS_TIME Convert GPST <-> BDT for the nominal digital reference model.
% Input is a full, normalized week and seconds-of-week. Both scales are
% continuous. This helper does not implement UTC or broadcast GGTO.
if ~isnumeric(week) || ~isnumeric(tow) || ~isscalar(week) || ~isscalar(tow) ...
        || ~isreal(week) || ~isreal(tow) || ~isfinite(week) || ~isfinite(tow) ...
        || week ~= floor(week) || week < 0 || week > 1e6 || tow < 0 || tow >= 604800
    error('gnss:InvalidTime','Expected a full nonnegative week and normalized seconds');
end
w = double(week);
s = double(tow);
if strcmp(source,'GPST')
    w = w - 1356;
    s = s - 14;
    if s < 0
        w = w - 1;
        s = min(s + 604800, 604800 - eps(604800));
    end
elseif strcmp(source,'BDT')
    w = w + 1356;
    s = s + 14;
    if s >= 604800
        w = w + 1;
        s = s - 604800;
    end
else
    error('gnss:InvalidTime','Source time scale must be GPST or BDT');
end
if w < 0 || w > 1e6
    error('gnss:InvalidTime','Converted week is outside the supported epoch range');
end
result = struct('week',w,'tow',s);
end
