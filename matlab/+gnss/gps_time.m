function t = gps_time(week,tow)
%GPS_TIME Normalize continuous GPS time, with no UTC or wall-clock lookup.
if ~isscalar(week) || ~isscalar(tow) || ~isreal(week) || ~isreal(tow) ...
        || ~isfinite(week) || ~isfinite(tow) ...
        || week~=fix(week) || abs(week)>1e6 || abs(tow)>1e12
    error('gnss:InvalidTime','Expected finite integer GPS week and seconds');
end
carry=floor(tow/604800);
t=struct('week',double(week)+carry,'tow',double(tow)-carry*604800);
end
